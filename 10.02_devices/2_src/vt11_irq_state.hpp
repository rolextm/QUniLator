#ifndef VT11_IRQ_STATE_HPP
#define VT11_IRQ_STATE_HPP
#include <atomic>
// VT11 interrupt conditions are latched, not counted.
struct vt11_irq_state_t {
 enum result_t { REJECTED, ALREADY_PENDING, ACCEPTED };
 std::atomic<unsigned> pending{0};
 int inflight = -1;
 bool active = false;
 void raise(unsigned source) {
  if (source < 3) pending.fetch_or(1u << source);
 }
 void clear_pending() { pending.store(0); }
 void reset() { clear_pending(); inflight = -1; active = false; }
 unsigned mask() const { return pending.load(); }
 int next() const {
  if (active) return -1;
  unsigned bits = mask();
  for (int i=0; i<3; ++i)
   if (bits & (1u << i)) return i;
  return -1;
 }
 void scheduled(int source, result_t result) {
  if (source < 0 || source >= 3 || result != ACCEPTED) return;
  pending.fetch_and(~(1u << source));
  inflight = source;
  active = true;
 }
 void completed(bool acknowledged) {
  if (!active) return;
  if (!acknowledged && inflight >= 0)
   pending.fetch_or(1u << inflight);
  inflight = -1;
  active = false;
 }
};
#endif
