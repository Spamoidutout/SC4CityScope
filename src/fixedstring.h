#pragma once
// Minimal cIGZString held by the plugin (no heap): cheat code name, names and paths read from the game, captions.
#include "common.h"
#include "sc4_ifaces.h"

class FixedString final : public cIGZString
{
public:
	explicit FixedString(const char* s = "") { FromChar(s); }
	bool QueryInterface(uint32_t riid, void** ppvObj) override
	{
		if (riid == GZIID_cIGZString || riid == GZIID_cIGZUnknown) { *ppvObj = this; return true; }
		return false;
	}
	uint32_t AddRef(void) override { return 1; }
	uint32_t Release(void) override { return 1; }
	uint32_t FromChar(char const* s) override { StrCopy(mText, sizeof(mText), s ? s : ""); return 1; }
	uint32_t FromChar(char const* s, uint32_t len) override
	{
		uint32_t n = 0;
		for (; s && n < len && n + 1 < sizeof(mText); ++n) { mText[n] = s[n]; }
		mText[n] = '\0';
		return 1;
	}
	char const* ToChar(void) const override { return mText; }
	char const* Data(void) const override { return mText; }
	uint32_t Strlen(void) const override { return static_cast<uint32_t>(StrLen(mText)); }
	bool IsEqual(cIGZString const* o, bool cs) const override { return o && IsEqual(o->ToChar(), o->Strlen(), cs); }
	bool IsEqual(cIGZString const& o, bool cs) const override { return IsEqual(o.ToChar(), o.Strlen(), cs); }
	bool IsEqual(char const* o, uint32_t len, bool) const override
	{
		if (len != Strlen()) { return false; }
		for (uint32_t i = 0; i < len; ++i) { if (o[i] != mText[i]) { return false; } }
		return true;
	}
	int32_t CompareTo(cIGZString const& o, bool cs) const override { return IsEqual(o, cs) ? 0 : 1; }
	int32_t CompareTo(char const* o, uint32_t len, bool cs) const override { return IsEqual(o, len, cs) ? 0 : 1; }
	cIGZString& operator=(cIGZString const& o) override { FromChar(o.ToChar()); return *this; }
	int32_t Copy(cIGZString const& o) override { FromChar(o.ToChar()); return 1; }
	int32_t Resize(uint32_t) override { return 0; }
	cIGZString* Append(char const* o, uint32_t len) override
	{
		uint32_t n = Strlen();
		for (uint32_t i = 0; o && i < len && n + 1 < sizeof(mText); ++i) { mText[n++] = o[i]; }
		mText[n] = '\0';
		return this;
	}
	cIGZString* Append(cIGZString const& o) override { return Append(o.ToChar(), o.Strlen()); }
	cIGZString* Insert(uint32_t, char const*, uint32_t) override { return this; }
	cIGZString* Insert(uint32_t, cIGZString const&) override { return this; }
	cIGZString* Replace(uint32_t, char const*, uint32_t) override { return this; }
	cIGZString* Replace(uint32_t, cIGZString const&) override { return this; }
	cIGZString* Erase(uint32_t, uint32_t) override { return this; }
	int32_t Find(char const*, uint32_t, bool) const override { return -1; }
	int32_t Find(cIGZString const&, uint32_t, bool) const override { return -1; }
	int32_t RFind(char const*, uint32_t, bool) const override { return -1; }
	int32_t RFind(cIGZString const&, uint32_t, bool) const override { return -1; }
	cIGZString* Sprintf(char const*, ...) override { return this; }
private:
	char mText[600];
};
