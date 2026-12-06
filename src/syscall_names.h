#pragma once

// OS3K syscalls: applets call the Neo OS with A-line opcodes $A000 + 4 * slot.
// The A-line exception (vector 10) looks the slot up in the OS jump table.
// See docs/file-formats.md and docs/debugging.md.

#include <cstdint>

namespace matneo {

// Slots 0..284 (Neo 3.21 has 285 slots, $A000..$A470).
constexpr int kSyscallSlots = 285;

// Name of a slot, or nullptr when it is unknown or empty.
const char *syscallName(int slot);
// Slot for an A-line opcode, or -1 when it is not $Axxx with the low two bits clear.
int syscallSlot(uint16_t opcode);

} // namespace matneo
