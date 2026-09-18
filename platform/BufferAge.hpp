#pragma once

namespace bqs::platform {

/*!
 * How many swaps ago the current back buffer was last presented.
 *
 * A damage-driven compositor may only repaint the damage of the last \c age
 * frames; anything older is already correct in the buffer it is about to draw
 * into. Returns 0 when the age cannot be established, which means the whole
 * output has to be repainted.
 *
 * The value comes from \c EGL_EXT_buffer_age or \c GLX_EXT_buffer_age, resolved
 * at run time so that B.QS neither links nor requires either. The DRM/KMS
 * backend will know the age of its own buffers directly.
 */
int queryBufferAge();

} // namespace bqs::platform
