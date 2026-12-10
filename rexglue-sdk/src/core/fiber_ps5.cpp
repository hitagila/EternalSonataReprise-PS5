/**
 * ReXGlue runtime - host fibers for the PS5 (FreeBSD-based, x86-64).
 *
 * The PS5's libkernel has getcontext/swapcontext but no makecontext, and its
 * libc's setjmp/longjmp save the signal mask with a system call per switch.
 * Fibers are cooperative and never change the signal mask, so a switch here
 * only saves what the System V ABI says a callee keeps: rbx, rbp, r12-r15,
 * the MXCSR control bits and the x87 control word, then swaps stacks.
 */

#include <rex/platform.h>

#if REX_PLATFORM_PS5

#include <rex/thread/fiber.h>

#include <cassert>
#include <cstdint>
#include <cstdlib>

// rex_ps5_fiber_switch(void** save_sp, void* load_sp): saves the caller's
// context on its stack, stores rsp in *save_sp, loads load_sp and returns
// into the context saved there.
// rex_ps5_fiber_start: the first "return" of a new fiber lands here, on its
// fresh stack, and calls Fiber::Trampoline with the ABI's alignment.
__asm__(
    ".text\n"
    ".p2align 4\n"
    ".globl rex_ps5_fiber_switch\n"
    ".type rex_ps5_fiber_switch,@function\n"
    "rex_ps5_fiber_switch:\n"
    "  pushq %rbp\n"
    "  pushq %rbx\n"
    "  pushq %r12\n"
    "  pushq %r13\n"
    "  pushq %r14\n"
    "  pushq %r15\n"
    "  subq $8, %rsp\n"
    "  stmxcsr (%rsp)\n"
    "  fnstcw 4(%rsp)\n"
    "  movq %rsp, (%rdi)\n"
    "  movq %rsi, %rsp\n"
    "  ldmxcsr (%rsp)\n"
    "  fldcw 4(%rsp)\n"
    "  addq $8, %rsp\n"
    "  popq %r15\n"
    "  popq %r14\n"
    "  popq %r13\n"
    "  popq %r12\n"
    "  popq %rbx\n"
    "  popq %rbp\n"
    "  ret\n"
    ".size rex_ps5_fiber_switch, .-rex_ps5_fiber_switch\n"
    ".p2align 4\n"
    ".globl rex_ps5_fiber_start\n"
    ".type rex_ps5_fiber_start,@function\n"
    "rex_ps5_fiber_start:\n"
    "  xorl %ebp, %ebp\n"  // end of the frame chain for unwinders
    "  andq $-16, %rsp\n"
    "  call rex_ps5_fiber_trampoline\n"
    "  ud2\n"
    ".size rex_ps5_fiber_start, .-rex_ps5_fiber_start\n");

extern "C" void rex_ps5_fiber_switch(void** save_sp, void* load_sp);
extern "C" void rex_ps5_fiber_start();

namespace rex::thread {

thread_local Fiber* Fiber::tls_current_ = nullptr;

/*static*/ void Fiber::Trampoline() {
  Fiber* f = tls_current_;
  f->entry_(f->arg_);
  // A guest fiber's entry never returns; there is nothing to return to.
  std::abort();
}

}  // namespace rex::thread

extern "C" void rex_ps5_fiber_trampoline() {
  rex::thread::Fiber::Trampoline();
}

namespace rex::thread {

Fiber* Fiber::ConvertCurrentThread() {
  auto* f = new Fiber();
  f->is_thread_fiber_ = true;  // sp_ is filled by the first switch away
  tls_current_ = f;
  return f;
}

Fiber* Fiber::Create(size_t stack_size, void (*entry)(void*), void* arg) {
  auto* f = new Fiber();
  f->entry_ = entry;
  f->arg_ = arg;
  f->stack_.resize(stack_size);

  // The frame rex_ps5_fiber_switch pops: MXCSR/x87 control, r15, r14, r13,
  // r12, rbx, rbp, then the return address (rex_ps5_fiber_start).
  uintptr_t top = reinterpret_cast<uintptr_t>(f->stack_.data() + f->stack_.size());
  top &= ~uintptr_t(15);
  auto* frame = reinterpret_cast<uint64_t*>(top) - 10;
  uint32_t mxcsr = 0;
  uint16_t fpu_control = 0;
  __asm__ volatile("stmxcsr %0" : "=m"(mxcsr));
  __asm__ volatile("fnstcw %0" : "=m"(fpu_control));
  frame[0] = uint64_t(mxcsr) | (uint64_t(fpu_control) << 32);
  for (int i = 1; i <= 6; ++i) {
    frame[i] = 0;  // r15, r14, r13, r12, rbx, rbp
  }
  frame[7] = reinterpret_cast<uint64_t>(&rex_ps5_fiber_start);
  frame[8] = 0;
  frame[9] = 0;
  f->sp_ = frame;
  return f;
}

void Fiber::SwitchTo(Fiber* target) {
  Fiber* from = tls_current_;
  assert(from && "SwitchTo before ConvertCurrentThread");
  if (from == target) {
    return;
  }
  tls_current_ = target;
  rex_ps5_fiber_switch(&from->sp_, target->sp_);
  // Resumed: someone switched back to `from`.
}

void Fiber::Destroy() {
  if (is_thread_fiber_) {
    tls_current_ = nullptr;
  } else {
    assert(this != tls_current_ && "Destroy called on the currently running fiber");
  }
  delete this;
}

}  // namespace rex::thread

#endif  // REX_PLATFORM_PS5
