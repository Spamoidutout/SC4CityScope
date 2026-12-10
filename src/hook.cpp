#include "hook.h"
#include "../third_party/hde/hde32.h"

namespace
{
	constexpr size_t kJumpSize = 5;
	constexpr size_t kMaxCopied = 32;

	void WriteRel32Jump(uint8_t* at, uintptr_t destination)
	{
		at[0] = 0xE9;
		*reinterpret_cast<int32_t*>(at + 1) = static_cast<int32_t>(destination - (reinterpret_cast<uintptr_t>(at) + 5));
	}
}

void LogPrologue(uintptr_t address)
{
	const uint8_t* p = reinterpret_cast<const uint8_t*>(address);
	size_t offset = 0;
	for (int i = 0; i < 6 && offset < 24; ++i) {
		hde32s hs;
		unsigned int len = hde32_disasm(p + offset, &hs);
		if (hs.flags & F_ERROR) {
			Log("    instruction %d: cannot decode (flags 0x%08X)", i, hs.flags);
			return;
		}
		char bytes[64];
		int n = 0;
		for (unsigned int k = 0; k < len; ++k) { n += wsprintfA(bytes + n, "%02X ", p[offset + k]); }
		Log("    +%02u: %s(length %u%s)", static_cast<unsigned>(offset), bytes, len,
			(hs.flags & F_RELATIVE) ? ", relative jump" : "");
		offset += len;
	}
}

bool InstallEntryHook(uintptr_t target, void* detour, void** outTrampoline)
{
	uint8_t* code = reinterpret_cast<uint8_t*>(target);

	// 1. Decode whole instructions until at least 5 bytes are covered.
	uint8_t copied[kMaxCopied + kJumpSize];
	size_t copiedLen = 0;
	size_t sourceLen = 0;

	// Relative call/jump (E8/E9 rel32) at offset `relocAt` in `copied` that must be re-targeted.
	int relocAt = -1;
	uintptr_t relocTarget = 0;

	while (sourceLen < kJumpSize) {
		hde32s hs;
		unsigned int len = hde32_disasm(code + sourceLen, &hs);
		if ((hs.flags & F_ERROR) || len == 0) {
			Log("ERROR: cannot decode the instruction at 0x%08X.", target + sourceLen);
			return false;
		}
		if (hs.opcode == 0xC3 || hs.opcode == 0xC2 || hs.opcode == 0xCC) {
			Log("ERROR: function 0x%08X is too short to be hooked.", target);
			return false;
		}
		if (hs.flags & F_RELATIVE) {
			// Only a 32-bit relative CALL/JMP can be relocated safely (e.g. a hook from another plugin).
			if ((hs.opcode == 0xE8 || hs.opcode == 0xE9) && len == 5 && relocAt < 0) {
				relocAt = static_cast<int>(copiedLen);
				relocTarget = target + sourceLen + 5 + static_cast<int32_t>(hs.imm.imm32);
			}
			else {
				Log("ERROR: relative jump that cannot be moved at the start of 0x%08X (opcode 0x%02X).", target, hs.opcode);
				return false;
			}
		}
		if (copiedLen + len > kMaxCopied) {
			Log("ERROR: prologue too long at 0x%08X.", target);
			return false;
		}
		for (unsigned int k = 0; k < len; ++k) { copied[copiedLen + k] = code[sourceLen + k]; }
		copiedLen += len;
		sourceLen += len;
	}

	// 2. Build the trampoline: copied instructions + jump back after them.
	uint8_t* trampoline = static_cast<uint8_t*>(VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
	if (!trampoline) {
		Log("ERROR: cannot allocate the trampoline memory.");
		return false;
	}
	for (size_t k = 0; k < copiedLen; ++k) { trampoline[k] = copied[k]; }
	if (relocAt >= 0) {
		uint8_t* insn = trampoline + relocAt;
		*reinterpret_cast<int32_t*>(insn + 1) =
			static_cast<int32_t>(relocTarget - (reinterpret_cast<uintptr_t>(insn) + 5));
	}
	WriteRel32Jump(trampoline + copiedLen, target + sourceLen);
	FlushInstructionCache(GetCurrentProcess(), trampoline, copiedLen + kJumpSize);

	// 3. Patch the function entry: JMP detour, then NOPs over the rest of the overwritten instructions.
	DWORD oldProtect = 0;
	if (!VirtualProtect(code, sourceLen, PAGE_EXECUTE_READWRITE, &oldProtect)) {
		Log("ERROR: VirtualProtect failed on 0x%08X.", target);
		return false;
	}
	*outTrampoline = trampoline; // must be valid before the jump is written
	WriteRel32Jump(code, reinterpret_cast<uintptr_t>(detour));
	for (size_t k = kJumpSize; k < sourceLen; ++k) { code[k] = 0x90; }
	DWORD ignored = 0;
	VirtualProtect(code, sourceLen, oldProtect, &ignored);
	FlushInstructionCache(GetCurrentProcess(), code, sourceLen);

	return true;
}
