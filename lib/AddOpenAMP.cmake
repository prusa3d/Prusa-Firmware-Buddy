# libmetal (openamp abstraction library)
add_library(
  libmetal
  OpenAMP/libmetal/lib/device.c
  OpenAMP/libmetal/lib/init.c
  OpenAMP/libmetal/lib/io.c
  OpenAMP/libmetal/lib/log.c
  OpenAMP/libmetal/lib/shmem.c
  OpenAMP/libmetal/lib/system/freertos/condition.c
  OpenAMP/libmetal/lib/system/freertos/freertos_device.c
  OpenAMP/libmetal/lib/system/freertos/freertos_init.c
  OpenAMP/libmetal/lib/system/freertos/freertos_io.c
  OpenAMP/libmetal/lib/system/freertos/freertos_shmem.c
  OpenAMP/libmetal/lib/system/freertos/template/sys.c
  OpenAMP/libmetal/lib/system/freertos/time.c
  )
target_include_directories(libmetal PUBLIC OpenAMP/libmetal/lib/include/)
target_link_libraries(libmetal FreeRTOS::FreeRTOS)
target_compile_definitions(
  libmetal PUBLIC METAL_FREERTOS METAL_INTERNAL METAL_MAX_DEVICE_REGIONS=2 VIRTIO_SLAVE_ONLY
  )
# Always optimize this library because we need space, and it complains about missing __atomic_load_8
# when compiling in debug mode
target_compile_options(libmetal PRIVATE -Os)

# openamp
add_library(
  openamp
  OpenAMP/open-amp/lib/remoteproc/remoteproc_virtio.c OpenAMP/open-amp/lib/rpmsg/rpmsg.c
  OpenAMP/open-amp/lib/rpmsg/rpmsg_virtio.c OpenAMP/open-amp/lib/virtio/virtio.c
  OpenAMP/open-amp/lib/virtio/virtqueue.c
  )
target_include_directories(openamp PUBLIC OpenAMP/open-amp/lib/include)
target_link_libraries(openamp libmetal)
target_compile_options(openamp PRIVATE -Wno-unused-but-set-variable)
# Always optimize this library because we need space, and it complains about missing __atomic_load_8
# when compiling in debug mode
target_compile_options(openamp PRIVATE -Os)
