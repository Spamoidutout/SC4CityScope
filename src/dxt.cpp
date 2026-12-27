// 1.1.0: DXT1 / DXT5 compression of the neighbours' pictures. See dxt.h.
// Per 4 x 4 block: the principal axis of the colours (power iteration on their covariance), its two extreme texels as
// the end colours (pulled in by a sixteenth), then a least-squares refinement of the end colours for the indices chosen
// (one instead of two, 10 % faster for 0.1 dB); the better is kept.
#include "dxt.h"

namespace Dxt {
namespace {

// best 5-bit and 6-bit value of each 8-bit channel value (the decoder expands v to (v << 3) | (v >> 2), (v << 2) | (v >> 4))
uint8_t gQ5[256], gQ6[256];
bool gTables = false;

int32_t Expand5(int32_t v) { return (v << 3) | (v >> 2); }
int32_t Expand6(int32_t v) { return (v << 2) | (v >> 4); }

void MakeTables()
{
	for (int32_t c = 0; c < 256; ++c) {
		int32_t best = 0, bestErr = 1 << 30;
		for (int32_t v = 0; v < 32; ++v) {
			const int32_t e = Expand5(v) - c;
			if (e * e < bestErr) { bestErr = e * e; best = v; }
		}
		gQ5[c] = static_cast<uint8_t>(best);
		best = 0; bestErr = 1 << 30;
		for (int32_t v = 0; v < 64; ++v) {
			const int32_t e = Expand6(v) - c;
			if (e * e < bestErr) { bestErr = e * e; best = v; }
		}
		gQ6[c] = static_cast<uint8_t>(best);
	}
	gTables = true;
}

struct Block
{
	int32_t c[16][3];  // r, g, b
	uint8_t a[16];
	bool use[16];      // the colour counts
	int32_t n;         // texels that count
};

int32_t ClampByte(float v) { return v <= 0.0f ? 0 : (v >= 255.0f ? 255 : static_cast<int32_t>(v + 0.5f)); }

uint16_t Pack565(const float* e)
{
	return static_cast<uint16_t>((gQ5[ClampByte(e[0])] << 11) | (gQ6[ClampByte(e[1])] << 5) | gQ5[ClampByte(e[2])]);
}

void Unpack565(uint16_t c, int32_t* o)
{
	o[0] = Expand5(c >> 11);
	o[1] = Expand6((c >> 5) & 63);
	o[2] = Expand5(c & 31);
}

// palette of two end colours: four colours, or three (the fourth: transparent black)
void Palette(uint16_t c0, uint16_t c1, bool four, int32_t p[4][3])
{
	Unpack565(c0, p[0]);
	Unpack565(c1, p[1]);
	for (int32_t k = 0; k < 3; ++k) {
		if (four) {
			p[2][k] = (2 * p[0][k] + p[1][k]) / 3;
			p[3][k] = (p[0][k] + 2 * p[1][k]) / 3;
		}
		else {
			p[2][k] = (p[0][k] + p[1][k]) / 2;
			p[3][k] = 0;
		}
	}
}

// index of each texel that counts: its position along the line of the end colours, cut at the middles between the
// palette entries (the entries lie on that line); index 3 kept for the transparent ones in the three-colour mode.
// Returns the total squared error.
int32_t Fit(const Block& b, const int32_t p[4][3], bool four, uint8_t* idx)
{
	const int32_t d[3] = { p[0][0] - p[1][0], p[0][1] - p[1][1], p[0][2] - p[1][2] };
	const int32_t dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
	int32_t total = 0;
	for (int32_t i = 0; i < 16; ++i) {
		if (!b.use[i]) { idx[i] = four ? 0 : 3; continue; }
		int32_t k = 0;
		if (dd > 0) {
			// t = position x 6 dd (0: end colour 1, 6 dd: end colour 0)
			const int32_t t = 6 * ((b.c[i][0] - p[1][0]) * d[0] + (b.c[i][1] - p[1][1]) * d[1] + (b.c[i][2] - p[1][2]) * d[2]);
			if (four) { k = t > 5 * dd ? 0 : (t > 3 * dd ? 2 : (t > dd ? 3 : 1)); }
			else { k = t > 9 * dd / 2 ? 0 : (t > 3 * dd / 2 ? 2 : 1); }
		}
		idx[i] = static_cast<uint8_t>(k);
		const int32_t er = b.c[i][0] - p[k][0], eg = b.c[i][1] - p[k][1], eb = b.c[i][2] - p[k][2];
		total += er * er + eg * eg + eb * eb;
	}
	return total;
}

// end colours that fit best the texels for the indices chosen (least squares); false if they cannot be told apart
bool LeastSquares(const Block& b, const uint8_t* idx, bool four, float* e0, float* e1)
{
	static const float kW4[4] = { 1.0f, 0.0f, 2.0f / 3.0f, 1.0f / 3.0f };
	static const float kW3[4] = { 1.0f, 0.0f, 0.5f, 0.0f };
	const float* w = four ? kW4 : kW3;
	float aa = 0, ab = 0, bb = 0, ax[3] = { 0, 0, 0 }, bx[3] = { 0, 0, 0 };
	for (int32_t i = 0; i < 16; ++i) {
		if (!b.use[i] || (!four && idx[i] == 3)) { continue; }
		const float a = w[idx[i]], c = 1.0f - a;
		aa += a * a; ab += a * c; bb += c * c;
		for (int32_t k = 0; k < 3; ++k) { ax[k] += a * static_cast<float>(b.c[i][k]); bx[k] += c * static_cast<float>(b.c[i][k]); }
	}
	const float det = aa * bb - ab * ab;
	if (det < 1e-3f) { return false; }
	for (int32_t k = 0; k < 3; ++k) {
		e0[k] = (bb * ax[k] - ab * bx[k]) / det;
		e1[k] = (aa * bx[k] - ab * ax[k]) / det;
	}
	return true;
}

void Put16(uint8_t* out, uint16_t v) { out[0] = static_cast<uint8_t>(v); out[1] = static_cast<uint8_t>(v >> 8); }

// colour half of a block (8 bytes): four colours, or three and transparent (DXT1 with transparent texels)
void EncodeColours(const Block& b, bool four, uint8_t* out)
{
	uint8_t idx[16];
	uint16_t c0 = 0, c1 = 0;
	if (b.n == 0) {
		for (int32_t i = 0; i < 16; ++i) { idx[i] = four ? 0 : 3; }
	}
	else {
		float m[3] = { 0, 0, 0 };
		for (int32_t i = 0; i < 16; ++i) { if (b.use[i]) { for (int32_t k = 0; k < 3; ++k) { m[k] += static_cast<float>(b.c[i][k]); } } }
		for (int32_t k = 0; k < 3; ++k) { m[k] /= static_cast<float>(b.n); }
		float cov[3][3] = { { 0, 0, 0 }, { 0, 0, 0 }, { 0, 0, 0 } };
		for (int32_t i = 0; i < 16; ++i) {
			if (!b.use[i]) { continue; }
			const float d[3] = { b.c[i][0] - m[0], b.c[i][1] - m[1], b.c[i][2] - m[2] };
			for (int32_t r = 0; r < 3; ++r) { for (int32_t s = 0; s < 3; ++s) { cov[r][s] += d[r] * d[s]; } }
		}
		// principal axis: power iteration from the row of the largest variance
		int32_t start = 0;
		for (int32_t k = 1; k < 3; ++k) { if (cov[k][k] > cov[start][start]) { start = k; } }
		float v[3] = { cov[start][0], cov[start][1], cov[start][2] };
		bool axis = cov[start][start] > 0.5f;
		for (int32_t it = 0; it < 4 && axis; ++it) {
			const float nv[3] = { cov[0][0] * v[0] + cov[0][1] * v[1] + cov[0][2] * v[2],
			                      cov[1][0] * v[0] + cov[1][1] * v[1] + cov[1][2] * v[2],
			                      cov[2][0] * v[0] + cov[2][1] * v[1] + cov[2][2] * v[2] };
			float big = 0;
			for (int32_t k = 0; k < 3; ++k) { const float a = nv[k] < 0 ? -nv[k] : nv[k]; if (a > big) { big = a; } }
			if (big < 1e-6f) { axis = false; break; }
			for (int32_t k = 0; k < 3; ++k) { v[k] = nv[k] / big; }
		}
		float e0[3] = { m[0], m[1], m[2] }, e1[3] = { m[0], m[1], m[2] };
		if (axis) {
			float lo = 0, hi = 0;
			int32_t iLo = -1, iHi = -1;
			for (int32_t i = 0; i < 16; ++i) {
				if (!b.use[i]) { continue; }
				const float t = (b.c[i][0] - m[0]) * v[0] + (b.c[i][1] - m[1]) * v[1] + (b.c[i][2] - m[2]) * v[2];
				if (iLo < 0 || t < lo) { lo = t; iLo = i; }
				if (iHi < 0 || t > hi) { hi = t; iHi = i; }
			}
			for (int32_t k = 0; k < 3; ++k) {
				const float a = static_cast<float>(b.c[iHi][k]), c = static_cast<float>(b.c[iLo][k]), inset = (a - c) / 16.0f;
				e0[k] = a - inset;
				e1[k] = c + inset;
			}
		}
		int32_t p[4][3];
		c0 = Pack565(e0);
		c1 = Pack565(e1);
		Palette(c0, c1, four, p);
		int32_t err = Fit(b, p, four, idx);
		for (int32_t it = 0; it < 1 && err > 0; ++it) {
			float f0[3], f1[3];
			if (!LeastSquares(b, idx, four, f0, f1)) { break; }
			const uint16_t d0 = Pack565(f0), d1 = Pack565(f1);
			if (d0 == c0 && d1 == c1) { break; }
			uint8_t trial[16];
			Palette(d0, d1, four, p);
			const int32_t e = Fit(b, p, four, trial);
			if (e >= err) { break; }
			err = e; c0 = d0; c1 = d1;
			for (int32_t i = 0; i < 16; ++i) { idx[i] = trial[i]; }
		}
		// the decoder reads the mode from the order of the end colours: c0 > c1 four colours, c0 <= c1 three
		if (four) {
			if (c0 < c1) {
				const uint16_t t = c0; c0 = c1; c1 = t;
				for (int32_t i = 0; i < 16; ++i) { idx[i] ^= 1; }
			}
			else if (c0 == c1) {
				for (int32_t i = 0; i < 16; ++i) { idx[i] = 0; }
			}
		}
		else if (c0 > c1) {
			const uint16_t t = c0; c0 = c1; c1 = t;
			for (int32_t i = 0; i < 16; ++i) { if (idx[i] < 2) { idx[i] ^= 1; } }
		}
	}
	Put16(out, c0);
	Put16(out + 2, c1);
	uint32_t bits = 0;
	for (int32_t i = 0; i < 16; ++i) { bits |= static_cast<uint32_t>(idx[i]) << (2 * i); }
	for (int32_t k = 0; k < 4; ++k) { out[4 + k] = static_cast<uint8_t>(bits >> (8 * k)); }
}

// alpha half of a DXT5 block (8 bytes): the block's highest and lowest alpha, and 6 levels between them
void EncodeAlpha(const Block& b, uint8_t* out)
{
	int32_t lo = 255, hi = 0;
	for (int32_t i = 0; i < 16; ++i) { if (b.a[i] < lo) { lo = b.a[i]; } if (b.a[i] > hi) { hi = b.a[i]; } }
	out[0] = static_cast<uint8_t>(hi);
	out[1] = static_cast<uint8_t>(lo);
	uint32_t bitsLo = 0, bitsHi = 0;  // 48 bits of indices
	if (hi > lo) {
		int32_t level[8];
		level[0] = hi; level[1] = lo;
		for (int32_t k = 2; k < 8; ++k) { level[k] = ((8 - k) * hi + (k - 1) * lo) / 7; }
		for (int32_t i = 0; i < 16; ++i) {
			int32_t best = 0, bestErr = 1 << 30;
			for (int32_t k = 0; k < 8; ++k) {
				const int32_t e = (b.a[i] - level[k]) * (b.a[i] - level[k]);
				if (e < bestErr) { bestErr = e; best = k; }
			}
			const int32_t bit = 3 * i;
			if (bit < 32) { bitsLo |= static_cast<uint32_t>(best) << bit; if (bit > 29) { bitsHi |= static_cast<uint32_t>(best) >> (32 - bit); } }
			else { bitsHi |= static_cast<uint32_t>(best) << (bit - 32); }
		}
	}
	for (int32_t k = 0; k < 4; ++k) { out[2 + k] = static_cast<uint8_t>(bitsLo >> (8 * k)); }
	out[6] = static_cast<uint8_t>(bitsHi);
	out[7] = static_cast<uint8_t>(bitsHi >> 8);
}

}  // namespace

void Init() { if (!gTables) { MakeTables(); } }

void Compress(const uint32_t* argb, int32_t stride, int32_t x0, int32_t y0, int32_t width, int32_t height, bool dxt5, uint8_t* out)
{
	Init();
	Block b;
	for (int32_t by = 0; by < height; by += 4) {
		for (int32_t bx = 0; bx < width; bx += 4) {
			b.n = 0;
			int32_t opaque = 0;
			for (int32_t i = 0; i < 16; ++i) {
				const uint32_t p = argb[(y0 + by + (i >> 2)) * stride + x0 + bx + (i & 3)];
				b.c[i][0] = static_cast<int32_t>((p >> 16) & 0xFF);
				b.c[i][1] = static_cast<int32_t>((p >> 8) & 0xFF);
				b.c[i][2] = static_cast<int32_t>(p & 0xFF);
				b.a[i] = static_cast<uint8_t>(p >> 24);
				// DXT1: the opaque texels; DXT5: every texel with a colour (the transparent ones far from the picture are black)
				b.use[i] = dxt5 ? (p != 0) : (b.a[i] >= 128);
				if (b.use[i]) { ++b.n; }
				if (b.a[i] >= 128) { ++opaque; }
			}
			if (dxt5) {
				EncodeAlpha(b, out);
				EncodeColours(b, true, out + 8);
				out += 16;
			}
			else {
				EncodeColours(b, opaque == 16, out);  // a transparent texel: three colours and transparent
				out += 8;
			}
		}
	}
}

void Decompress(const uint8_t* in, int32_t size, bool dxt5, uint32_t* argb)
{
	for (int32_t by = 0; by < size; by += 4) {
		for (int32_t bx = 0; bx < size; bx += 4) {
			int32_t alpha[16];
			for (int32_t i = 0; i < 16; ++i) { alpha[i] = 255; }
			if (dxt5) {
				const int32_t a0 = in[0], a1 = in[1];
				int32_t level[8];
				level[0] = a0; level[1] = a1;
				if (a0 > a1) { for (int32_t k = 2; k < 8; ++k) { level[k] = ((8 - k) * a0 + (k - 1) * a1) / 7; } }
				else {
					for (int32_t k = 2; k < 6; ++k) { level[k] = ((6 - k) * a0 + (k - 1) * a1) / 5; }
					level[6] = 0; level[7] = 255;
				}
				const uint32_t lo = static_cast<uint32_t>(in[2]) | (static_cast<uint32_t>(in[3]) << 8) | (static_cast<uint32_t>(in[4]) << 16) | (static_cast<uint32_t>(in[5]) << 24);
				const uint32_t hi = static_cast<uint32_t>(in[6]) | (static_cast<uint32_t>(in[7]) << 8);
				for (int32_t i = 0; i < 16; ++i) {
					const int32_t bit = 3 * i;
					uint32_t k = 0;
					if (bit + 3 <= 32) { k = (lo >> bit) & 7; }
					else if (bit >= 32) { k = (hi >> (bit - 32)) & 7; }
					else { k = ((lo >> bit) | (hi << (32 - bit))) & 7; }
					alpha[i] = level[k];
				}
				in += 8;
			}
			const uint16_t c0 = static_cast<uint16_t>(in[0] | (in[1] << 8)), c1 = static_cast<uint16_t>(in[2] | (in[3] << 8));
			const bool four = dxt5 || c0 > c1;
			int32_t p[4][3];
			Palette(c0, c1, four, p);
			const uint32_t bits = static_cast<uint32_t>(in[4]) | (static_cast<uint32_t>(in[5]) << 8) | (static_cast<uint32_t>(in[6]) << 16) | (static_cast<uint32_t>(in[7]) << 24);
			for (int32_t i = 0; i < 16; ++i) {
				const uint32_t k = (bits >> (2 * i)) & 3;
				int32_t a = alpha[i];
				if (!four && k == 3) { a = 0; }
				argb[(by + (i >> 2)) * size + bx + (i & 3)] = (static_cast<uint32_t>(a) << 24) | (static_cast<uint32_t>(p[k][0]) << 16)
					| (static_cast<uint32_t>(p[k][1]) << 8) | static_cast<uint32_t>(p[k][2]);
			}
			in += 8;
		}
	}
}

}
