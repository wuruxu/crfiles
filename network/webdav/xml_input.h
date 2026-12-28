// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_WEBDAV_XML_INPUT_H_
#define CRFILES_NETWORK_WEBDAV_XML_INPUT_H_

#include <cstdint>
#include "third_party/rust/cxx/v1/cxx.h"

namespace crfiles::dav {
class XmlInput {
 public:
  virtual ~XmlInput() = default;
  virtual int32_t Read(rust::Slice<uint8_t> buffer) const = 0;
};
}
#endif
