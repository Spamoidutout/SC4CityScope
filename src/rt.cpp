// Tiny freestanding runtime: the DLL is built without the C runtime.
#include "sc4_types.h"

extern "C" {
	int _fltused = 0;

	void* __cdecl memset(void* dest, int value, size_t count)
	{
		__asm {
			push edi
			mov edi, dest
			mov eax, value
			mov ecx, count
			cld
			rep stosb
			pop edi
		}
		return dest;
	}

	void* __cdecl memcpy(void* dest, const void* src, size_t count)
	{
		__asm {
			push esi
			push edi
			mov edi, dest
			mov esi, src
			mov ecx, count
			cld
			rep movsb
			pop edi
			pop esi
		}
		return dest;
	}

	// Stack probe for frames larger than one page (same contract as MSVC's _chkstk: size in eax,
	// esp lowered on return).
	__declspec(naked) void _chkstk(void)
	{
		__asm {
			push ecx
			lea ecx, [esp + 4]
			sub ecx, eax
			sbb eax, eax
			not eax
			and ecx, eax
			mov eax, esp
			and eax, 0xFFFFF000
		cs10:
			cmp ecx, eax
			jb cs20
			mov eax, ecx
			pop ecx
			xchg esp, eax
			mov eax, dword ptr [eax]
			mov dword ptr [esp], eax
			ret
		cs20:
			sub eax, 0x1000
			test dword ptr [eax], eax
			jmp cs10
		}
	}

	void* __cdecl memmove(void* dest, const void* src, size_t count)
	{
		volatile uint8_t* d = static_cast<volatile uint8_t*>(dest);
		const volatile uint8_t* s = static_cast<const volatile uint8_t*>(src);
		if (d < s) { while (count--) { *d++ = *s++; } }
		else { d += count; s += count; while (count--) { *--d = *--s; } }
		return dest;
	}

	int __cdecl abs(int v) { return v < 0 ? -v : v; }

	size_t __cdecl strlen(const char* s) { size_t n = 0; while (s[n]) { ++n; } return n; }

	int __cdecl _purecall(void) { return 0; }
}
