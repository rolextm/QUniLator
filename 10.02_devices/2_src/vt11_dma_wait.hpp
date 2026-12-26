#ifndef VT11_DMA_WAIT_HPP
#define VT11_DMA_WAIT_HPP
// Injectable polling logic shared by the VT11 and its host regression test.
// The caller must keep new DMA requests inhibited throughout this wait.
template<class Ready, class Sleep>
bool vt11_dma_wait_ready(Ready ready, Sleep sleep,
                         unsigned limit_ms = 250, unsigned step_ms = 5) {
 if (ready()) return true;
 if (!step_ms) return false;
 unsigned elapsed = 0;
 while (elapsed < limit_ms) {
  unsigned delay = step_ms < limit_ms - elapsed ? step_ms : limit_ms - elapsed;
  sleep(delay);
  elapsed += delay;
  if (ready()) return true;
 }
 return false;
}
#endif
