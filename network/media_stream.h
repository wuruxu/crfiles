// Copyright 2026 The Chromium Authors
#ifndef CRFILES_NETWORK_MEDIA_STREAM_H_
#define CRFILES_NETWORK_MEDIA_STREAM_H_

#include <cstdint>
#include "base/functional/callback.h"
#include <memory>
#include <string>
#include <string_view>

namespace crfiles {
using MediaReply = base::OnceCallback<void(std::string)>;
using MediaRead = base::RepeatingCallback<void(int64_t, int64_t, MediaReply)>;
std::string_view MediaType(std::string_view name);

// One authenticated resource per helper. The browser receives only an opaque,
// expiring loopback URL. No arbitrary origin, path or header forwarding.
class MediaStream {
 public:
  virtual ~MediaStream() = default;
  virtual std::string Listen() = 0;
};
std::unique_ptr<MediaStream> CreateStream(std::string mime, int64_t size, MediaRead read);
}
#endif
