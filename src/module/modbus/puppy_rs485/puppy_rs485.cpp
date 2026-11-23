/// @file
#include <modbus/puppy_rs485.hpp>

#include <array>
#include <bsod/bsod.h>
#include <freertos/binary_semaphore.hpp>
#include <freertos/critical_section.hpp>

namespace modbus::puppy_rs485 {

namespace {

    constexpr uint32_t rx_dma_ccr = DMA_CCR_PL_1 | DMA_CCR_MINC; // peripheral to memory, byte
    constexpr uint32_t tx_dma_ccr = DMA_CCR_PL_0 | DMA_CCR_MINC | DMA_CCR_DIR; // memory to peripheral, byte
    // The DMA interrupt vectors are not ours
    static_assert(((rx_dma_ccr | tx_dma_ccr) & (DMA_CCR_TCIE | DMA_CCR_HTIE | DMA_CCR_TEIE)) == 0);

    constexpr uint32_t rx_error_flags = USART_ICR_ORECF | USART_ICR_FECF | USART_ICR_NECF | USART_ICR_PECF;

    struct DmaChannel {
        DMA_Channel_TypeDef *channel;
        DMAMUX_Channel_TypeDef *mux;
        uint32_t clear_flags_mask; ///< Global flag of the channel in DMA IFCR
        uint32_t mux_clear_mask;

        void setup(uint32_t request) const {
            channel->CCR = 0; // the bootloader leaves the channel at its reset state; this also clears EN
            mux->CCR = request & DMAMUX_CxCR_DMAREQ_ID;
            clear_flags();
        }

        void clear_flags() const {
            DMA1->IFCR = clear_flags_mask;
            DMAMUX1_ChannelStatus->CFR = mux_clear_mask;
        }

        void stop() const {
            channel->CCR &= ~DMA_CCR_EN;
            clear_flags();
        }

        void start(uint32_t ccr, volatile void *peripheral, void *memory, uint32_t count) const {
            channel->CCR = ccr; // EN must be clear while the addresses and the count change
            channel->CPAR = reinterpret_cast<uint32_t>(peripheral);
            channel->CMAR = reinterpret_cast<uint32_t>(memory);
            channel->CNDTR = count;
            channel->CCR = ccr | DMA_CCR_EN;
        }

        uint32_t remaining() const {
            return channel->CNDTR;
        }
    };

    // The DMAMUX channel n routes DMA1 channel n + 1
    const DmaChannel rx_dma { DMA1_Channel2, DMAMUX1_Channel1, DMA_IFCR_CGIF2, DMAMUX_CFR_CSOF1 };
    const DmaChannel tx_dma { DMA1_Channel3, DMAMUX1_Channel2, DMA_IFCR_CGIF3, DMAMUX_CFR_CSOF2 };

    using Buffer = std::array<std::byte, max_frame_size>;

    struct State {
        Config config;
        // The Modbus layer reads and writes 16-bit words in place
        alignas(uint16_t) std::array<Buffer, 2> buffers;
        // Buffer ownership, written in the interrupt or in a critical section:
        Buffer *receiving = nullptr; ///< DMA target
        Buffer *volatile pending = nullptr; ///< Handed over by the interrupt, permit given, not yet taken by the task
        volatile size_t pending_size = 0;
        Buffer *volatile taken = nullptr; ///< Returned by receive(), the task works on it
        bool receiver_on = false; ///< Task only
        freertos::BinarySemaphore rx_semaphore;
        freertos::BinarySemaphore tx_semaphore;
    };
    State state;

    Buffer &other_buffer(const Buffer &buffer) {
        return &buffer == &state.buffers[0] ? state.buffers[1] : state.buffers[0];
    }

    void set_de(bool active) {
        if (state.config.de) {
            state.config.de->write(active);
        }
    }

    bool is_transmitting() {
        return USART1->CR1 & USART_CR1_TCIE;
    }

    /// Interrupt or critical section
    void start_rx_dma(Buffer &buffer) {
        state.receiving = &buffer;
        rx_dma.start(rx_dma_ccr, &USART1->RDR, buffer.data(), buffer.size());
        SET_BIT(USART1->CR3, USART_CR3_DMAR);
    }

    /// Interrupt or critical section
    void stop_rx_dma() {
        CLEAR_BIT(USART1->CR3, USART_CR3_DMAR);
        rx_dma.stop();
    }

    /// Interrupt or critical section
    void arm_receiver(Buffer &buffer) {
        USART1->ICR = USART_ICR_RTOCF | rx_error_flags;
        start_rx_dma(buffer);
        SET_BIT(USART1->CR1, USART_CR1_RE);
    }

    void handle_frame_end(uint32_t isr) {
        if (is_transmitting()) {
            // A stale flag from before the transmission; the transmit-complete interrupt re-arms the receiver
            return;
        }

        stop_rx_dma();
        const size_t received = max_frame_size - rx_dma.remaining();
        // A byte with a reception error raises no DMA request (CR3.DDRE is 0), so it is
        // missing from the buffer and the CRC rejects the frame
        USART1->ICR = rx_error_flags;
        // The DMA stopped at the buffer end and more bytes came: one waits in the data
        // register, the rest overran. An erroneous byte does not set RXNE (CR3.DDRE is 0).
        const bool too_long = (isr & (USART_ISR_RXNE_RXFNE | USART_ISR_ORE)) != 0;
        if (too_long) {
            // The waiting byte must not become the first byte of the next frame
            USART1->RQR = USART_RQR_RXFRQ;
        }

        Buffer &buffer = *state.receiving;
        // A frame for us that is too long is dropped here, so the request that follows it
        // does not find the task still busy with it. So is a frame for us while the task
        // still holds the other buffer.
        const bool hand_over = received > 0
            && !too_long
            && std::to_integer<uint8_t>(buffer[0]) == state.config.address
            && state.pending == nullptr
            && state.taken == nullptr;

        if (!hand_over) {
            // Reuse this buffer. An empty frame also follows every re-arm: the timeout counter
            // runs while RE is off and RTOF is set as soon as RE goes on with the timeout
            // elapsed.
            start_rx_dma(buffer);
            return;
        }

        start_rx_dma(other_buffer(buffer));
        state.pending_size = received;
        state.pending = &buffer;
        // The task consumes the permit before it clears pending, so a second permit cannot be there
        state.rx_semaphore.release_from_isr();
    }

    /// Interrupt
    void finish_transmission() {
        CLEAR_BIT(USART1->CR1, USART_CR1_TCIE);
        CLEAR_BIT(USART1->CR3, USART_CR3_DMAT);
        tx_dma.stop();
        if (state.config.de) {
            CLEAR_BIT(USART1->CR1, USART_CR1_TE);
        }
        set_de(false);
        arm_receiver(*state.receiving);
    }

} // namespace

void init(const Config &config) {
    state.config = config;
    rx_dma.setup(DMA_REQUEST_USART1_RX);
    tx_dma.setup(DMA_REQUEST_USART1_TX);

    // The board enabled UE, TE and RE. Setting TE sends an idle character. With a GPIO DE,
    // TE is set only after DE for each answer: the idle character gives the transceiver
    // time to switch on. When the USART drives DE, TE stays on for good.
    CLEAR_BIT(USART1->CR1, USART_CR1_RE | USART_CR1_IDLEIE | USART_CR1_RTOIE | USART_CR1_TCIE | USART_CR1_RXNEIE_RXFNEIE);
    if (state.config.de) {
        CLEAR_BIT(USART1->CR1, USART_CR1_TE);
    }
    CLEAR_BIT(USART1->CR3, USART_CR3_DMAR | USART_CR3_DMAT | USART_CR3_EIE);
    USART1->ICR = USART_ICR_IDLECF | USART_ICR_TCCF | rx_error_flags;
    set_de(false);
    MODIFY_REG(USART1->RTOR, USART_RTOR_RTO, receiver_timeout_bits);
    SET_BIT(USART1->CR2, USART_CR2_RTOEN);
    USART1->ICR = USART_ICR_RTOCF;
}

WritableBytes receive(uint32_t timeout_ms) {
    if (!state.receiver_on) {
        freertos::CriticalSection critical_section;
        arm_receiver(state.buffers[0]);
        SET_BIT(USART1->CR1, USART_CR1_RTOIE);
        state.receiver_on = true;
    }

    state.taken = nullptr; // frees the buffer returned by the previous call
    if (!state.rx_semaphore.try_acquire_for(timeout_ms)) {
        return {};
    }
    freertos::CriticalSection critical_section;
    Buffer *const buffer = state.pending;
    state.taken = buffer;
    state.pending = nullptr;
    return { buffer->data(), state.pending_size };
}

bool transmit(Bytes frame) {
    contract_assert(!frame.empty() && frame.size() <= max_frame_size);

    {
        freertos::CriticalSection critical_section;
        // The request is answered: its buffer is free for the next frame
        state.taken = nullptr;
        if (rx_dma.remaining() != max_frame_size) {
            return false;
        }
        CLEAR_BIT(USART1->CR1, USART_CR1_RE);
        stop_rx_dma();
        set_de(true);
        USART1->ICR = USART_ICR_TCCF;
        tx_dma.start(tx_dma_ccr, &USART1->TDR, const_cast<std::byte *>(frame.data()), frame.size());
        SET_BIT(USART1->CR1, USART_CR1_TCIE);
        if (state.config.de) {
            // The idle character goes out first; the DMA fills the data register long
            // before it ends, so the transmit-complete flag waits for the last byte
            SET_BIT(USART1->CR1, USART_CR1_TE);
        }
        SET_BIT(USART1->CR3, USART_CR3_DMAT);
    }
    // A transmission that never completes is a hardware fault; the task watchdog resets the board
    state.tx_semaphore.acquire();
    return true;
}

void usart_isr() {
    const uint32_t isr = USART1->ISR;
    const uint32_t cr1 = USART1->CR1;
    if ((isr & USART_ISR_RTOF) && (cr1 & USART_CR1_RTOIE)) {
        USART1->ICR = USART_ICR_RTOCF;
        handle_frame_end(isr);
    }
    if ((isr & USART_ISR_TC) && (cr1 & USART_CR1_TCIE)) {
        USART1->ICR = USART_ICR_TCCF;
        finish_transmission();
        state.tx_semaphore.release_from_isr();
    }
}

} // namespace modbus::puppy_rs485
