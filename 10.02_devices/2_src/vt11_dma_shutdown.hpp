#ifndef VT11_DMA_SHUTDOWN_HPP
#define VT11_DMA_SHUTDOWN_HPP
// Pure shutdown decision. No hardware operations.
inline bool vt11_dma_shutdown_safe(bool quiesced, bool released,
                                   bool recovery_ready) {
 return quiesced && released && recovery_ready;
}
#endif
