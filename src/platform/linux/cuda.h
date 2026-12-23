/**
 * @file src/platform/linux/cuda.h
 * @brief NVENC on Linux: pictures go from OpenGL to the encoder through the driver's CUDA library.
 */
#pragma once

#if defined(SUNSHINE_BUILD_CUDA)
  // standard includes
  #include <memory>

namespace platf {
  struct avcodec_encode_device_t;
}  // namespace platf

namespace cuda {
  /**
   * @brief Encoding device for pictures in main memory (X11, or a screen on another GPU).
   * @param width Width of captured frames.
   * @param height Height of captured frames.
   * @param vram Must be false: pictures on the GPU use make_avcodec_gl_encode_device().
   * @return FFmpeg encoding device context, or nullptr without an NVIDIA driver.
   */
  std::unique_ptr<platf::avcodec_encode_device_t> make_avcodec_encode_device(int width, int height, bool vram);

  /**
   * @brief Create a GL->CUDA encoding device for consuming captured dmabufs.
   * @param width Width of captured frames.
   * @param height Height of captured frames.
   * @param offset_x Offset of content in captured frame.
   * @param offset_y Offset of content in captured frame.
   * @return FFmpeg encoding device context, or nullptr without an NVIDIA driver.
   */
  std::unique_ptr<platf::avcodec_encode_device_t> make_avcodec_gl_encode_device(int width, int height, int offset_x, int offset_y);
}  // namespace cuda

#endif
