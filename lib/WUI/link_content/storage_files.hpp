#pragma once

#include "../nhttp/handler.h"

namespace nhttp::link_content {

class StorageFiles final : public handler::Selector {
public:
    virtual Accepted accept(const handler::RequestParser &parser, handler::Step &out) const override;
};

extern const StorageFiles storage_files;

} // namespace nhttp::link_content
