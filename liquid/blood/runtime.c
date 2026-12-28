// The parts of Blood's runtime that the liquid needs on the board. The real one needs an operating system or a browser.
#include <stdint.h>
#include <stdlib.h>

int esp_rom_printf(const char *format, ...);

// Every call from C saves and restores these, for memory that Blood code allocates. The liquid never allocates, and
// build.py refuses it if it starts to, so they stay 0 and both cores can share them.
void *__blood_arena_base;
uint64_t __blood_arena_wm;
void *__blood_arena_drops;  // what to clean up in that memory
_Alignas(16) uint8_t __blood_rt_tls[512];
void __blood_export_enter(void *frame, void *arena, uint64_t mark) {}
void __blood_export_leave(void *frame) {}
void __blood_arena_restore(uint64_t mark) {}
void __blood_arena_foreign_exit(void) {}

// A failed check in Blood code. It prints what it knows, then restarts the board.
#define TRAP(name)                                                                                    \
  _Noreturn __attribute__((cold, noinline)) void __blood_trap_##name##_id(uint32_t function, uint32_t place) { \
    esp_rom_printf("\nBlood trap: " #name ", function %08x, place %d\n", function, (int) place);      \
    abort();                                                                                          \
  }
TRAP(assertion_failed)
TRAP(bounds_check)
TRAP(division_by_zero)
TRAP(integer_overflow)
TRAP(requires_violation)
TRAP(shift_out_of_bounds)
TRAP(step_budget_exceeded)
