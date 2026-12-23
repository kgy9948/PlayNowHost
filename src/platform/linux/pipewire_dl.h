/**
 * @file src/platform/linux/pipewire_dl.h
 * @brief libpipewire, loaded when it is first needed, so PlayNow Host also starts on computers without PipeWire.
 *
 * Include it after <pipewire/pipewire.h>: the calls below then go through the loaded library.
 */
#pragma once

#include <dlfcn.h>
#include <pipewire/pipewire.h>

namespace pwdl {
#define PLAYNOW_PW_CALLS(X) \
  X(pw_init) \
  X(pw_properties_new) \
  X(pw_context_new) \
  X(pw_context_destroy) \
  X(pw_context_connect_fd) \
  X(pw_core_disconnect) \
  X(pw_stream_new) \
  X(pw_stream_destroy) \
  X(pw_stream_add_listener) \
  X(pw_stream_connect) \
  X(pw_stream_disconnect) \
  X(pw_stream_dequeue_buffer) \
  X(pw_stream_queue_buffer) \
  X(pw_stream_update_params) \
  X(pw_stream_state_as_string) \
  X(pw_thread_loop_new) \
  X(pw_thread_loop_destroy) \
  X(pw_thread_loop_get_loop) \
  X(pw_thread_loop_start) \
  X(pw_thread_loop_stop) \
  X(pw_thread_loop_lock) \
  X(pw_thread_loop_unlock)

  struct calls_t {
#define X(name) decltype(&::name) name = nullptr;
    PLAYNOW_PW_CALLS(X)
#undef X
  };

  inline calls_t calls;

  /** False when libpipewire is not installed. */
  inline bool load() {
    static const bool ok = [] {
      auto lib = dlopen("libpipewire-0.3.so.0", RTLD_NOW | RTLD_LOCAL);
      if (!lib) {
        return false;
      }
#define X(name) \
  calls.name = reinterpret_cast<decltype(calls.name)>(dlsym(lib, #name)); \
  if (!calls.name) { \
    return false; \
  }
      PLAYNOW_PW_CALLS(X)
#undef X
      return true;
    }();
    return ok;
  }
}  // namespace pwdl

#define pw_init pwdl::calls.pw_init
#define pw_properties_new pwdl::calls.pw_properties_new
#define pw_context_new pwdl::calls.pw_context_new
#define pw_context_destroy pwdl::calls.pw_context_destroy
#define pw_context_connect_fd pwdl::calls.pw_context_connect_fd
#define pw_core_disconnect pwdl::calls.pw_core_disconnect
#define pw_stream_new pwdl::calls.pw_stream_new
#define pw_stream_destroy pwdl::calls.pw_stream_destroy
#define pw_stream_add_listener pwdl::calls.pw_stream_add_listener
#define pw_stream_connect pwdl::calls.pw_stream_connect
#define pw_stream_disconnect pwdl::calls.pw_stream_disconnect
#define pw_stream_dequeue_buffer pwdl::calls.pw_stream_dequeue_buffer
#define pw_stream_queue_buffer pwdl::calls.pw_stream_queue_buffer
#define pw_stream_update_params pwdl::calls.pw_stream_update_params
#define pw_stream_state_as_string pwdl::calls.pw_stream_state_as_string
#define pw_thread_loop_new pwdl::calls.pw_thread_loop_new
#define pw_thread_loop_destroy pwdl::calls.pw_thread_loop_destroy
#define pw_thread_loop_get_loop pwdl::calls.pw_thread_loop_get_loop
#define pw_thread_loop_start pwdl::calls.pw_thread_loop_start
#define pw_thread_loop_stop pwdl::calls.pw_thread_loop_stop
#define pw_thread_loop_lock pwdl::calls.pw_thread_loop_lock
#define pw_thread_loop_unlock pwdl::calls.pw_thread_loop_unlock
