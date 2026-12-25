// The apps that play video share this folder. Each build says who it is:
//   APP_NAMESPACE  the app's C++ namespace, e.g. zlc. It brings core/log.h with APP_NAMESPACE::log.
//   APP_NAME       the name of the window, e.g. "ZLC"
//   APP_ENV        the start of the environment variables for tests, e.g. "ZLC_"
#pragma once

#include <cstdlib>

#include "core/log.h"

#if !defined(APP_NAMESPACE) || !defined(APP_NAME) || !defined(APP_ENV)
#error "shared/video needs APP_NAMESPACE, APP_NAME and APP_ENV"
#endif

namespace APP_NAMESPACE {
// The value of <APP_ENV><name>, null when it is not set or empty.
#define APP_GETENV(name) (::APP_NAMESPACE::given(std::getenv(APP_ENV name)))
inline const char* given(const char* value) { return value && *value ? value : nullptr; }
}  // namespace APP_NAMESPACE
