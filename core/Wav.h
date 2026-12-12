#pragma once
// WAV reader/writer: PCM 16/24/32 and float 32/64 in, any channel count; float32 out. AIFF and AIFF-C are read too
// (PCM 8/16/24/32, also little-endian, and float 32/64): the plugin takes them, and so must the tools that test it.
#include <cmath>
#include <cstdint>
#include <functional>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace reverbatim::wav
{
	struct Audio
	{
		double rate = 0;
		std::vector<std::vector<float>> channels;	// channels[c][frame]

		size_t frames() const { return channels.empty() ? 0 : channels[0].size(); }
	};

	// tells one recording from another by its samples, whatever its file is called or how it is stored (FNV-1a, 64 bits,
	// as 16 hex digits). A copy made by write() has the same one
	inline std::string hash(const Audio& _a)
	{
		uint64_t h = 0xcbf29ce484222325u;
		auto add = [&](uint32_t _v)
		{
			for (int i = 0; i < 4; ++i, _v >>= 8) h = (h ^ (_v & 0xFF)) * 0x100000001b3u;
		};
		add(static_cast<uint32_t>(_a.rate + 0.5));
		add(static_cast<uint32_t>(_a.channels.size()));
		for (const auto& c : _a.channels)
			for (float v : c)
			{
				uint32_t bits;
				std::memcpy(&bits, &v, 4);
				add(bits);
			}
		std::string out(16, '0');
		for (size_t i = 16; i-- > 0; h >>= 4) out[i] = "0123456789abcdef"[h & 15];
		return out;
	}

	namespace detail
	{
		inline uint32_t big32(const uint8_t* _p) { return static_cast<uint32_t>(_p[0]) << 24 | static_cast<uint32_t>(_p[1]) << 16 | static_cast<uint32_t>(_p[2]) << 8 | _p[3]; }

		// the sample rate of an AIFF: an 80-bit extended float, big-endian
		inline double extended(const uint8_t* _p)
		{
			const int exponent = ((_p[0] & 0x7F) << 8 | _p[1]) - 16383 - 63;
			uint64_t mantissa = 0;
			for (int i = 0; i < 8; ++i) mantissa = mantissa << 8 | _p[2 + i];
			return std::ldexp(static_cast<double>(mantissa), exponent) * (_p[0] & 0x80 ? -1 : 1);
		}

		inline bool readAiff(std::ifstream& _f, bool _compressed, Audio& _out, const std::function<bool(const char*)>& _fail)
		{
			uint16_t ch = 0, bits = 0;
			uint32_t frames = 0;
			double rate = 0;
			bool little = false, floating = false, haveFormat = false;
			while (_f)
			{
				uint8_t head[8];
				_f.read(reinterpret_cast<char*>(head), 8);
				if (!_f) break;
				const uint32_t len = big32(head + 4);
				if (!std::memcmp(head, "COMM", 4))
				{
					if (len < 18) return _fail("broken COMM chunk");
					std::vector<uint8_t> b(len);
					_f.read(reinterpret_cast<char*>(b.data()), len);
					ch = static_cast<uint16_t>(b[0] << 8 | b[1]);
					frames = big32(&b[2]);
					bits = static_cast<uint16_t>(b[6] << 8 | b[7]);
					rate = extended(&b[8]);
					if (_compressed)
					{
						if (len < 22) return _fail("broken COMM chunk");
						const std::string type(reinterpret_cast<const char*>(&b[18]), 4);
						if (type == "sowt") little = true;
						else if (type == "fl32" || type == "FL32" || type == "fl64" || type == "FL64") floating = true;
						else if (type != "NONE") return _fail("compressed AIFF-C");
					}
					haveFormat = true;
				}
				else if (!std::memcmp(head, "SSND", 4))
				{
					if (!haveFormat || !ch || rate < 1) return _fail("data before COMM");
					uint8_t offset[8];
					_f.read(reinterpret_cast<char*>(offset), 8);
					_f.seekg(big32(offset), std::ios::cur);
					const size_t bps = (bits + 7) / 8;
					if (floating ? (bits != 32 && bits != 64) : (bits < 8 || bits > 32)) return _fail("unsupported bit depth");
					const size_t n = std::min<size_t>(frames, (len - 8 - big32(offset)) / (bps * ch));
					std::vector<uint8_t> raw(n * bps * ch);
					_f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(raw.size()));
					_out.rate = rate;
					_out.channels.assign(ch, std::vector<float>(n));
					for (size_t i = 0; i < n; ++i)
						for (size_t c = 0; c < ch; ++c)
						{
							const uint8_t* p = &raw[(i * ch + c) * bps];
							uint64_t v = 0;	// as a big-endian number
							for (size_t k = 0; k < bps; ++k) v = v << 8 | p[little ? bps - 1 - k : k];
							float s;
							if (floating && bps == 4) { const uint32_t u = static_cast<uint32_t>(v); std::memcpy(&s, &u, 4); }
							else if (floating) { double d; std::memcpy(&d, &v, 8); s = static_cast<float>(d); }
							else
							{
								const int64_t signedV = static_cast<int64_t>(v << (64 - 8 * bps)) >> (64 - 8 * bps);
								s = static_cast<float>(static_cast<double>(signedV) / static_cast<double>(int64_t(1) << (8 * bps - 1)));
							}
							_out.channels[c][i] = s;
						}
					return n > 0 || _fail("no samples");
				}
				else _f.seekg(len + (len & 1), std::ios::cur);
			}
			return _fail("no sound data");
		}
	}

	inline bool read(const std::string& _path, Audio& _out, std::string* _error = nullptr)
	{
		auto fail = [&](const char* _why) { if (_error) *_error = _why; return false; };
		std::ifstream f(_path, std::ios::binary);
		if (!f) return fail("cannot open file");
		char hdr[12];
		f.read(hdr, 12);
		if (f && !std::memcmp(hdr, "FORM", 4) && (!std::memcmp(hdr + 8, "AIFF", 4) || !std::memcmp(hdr + 8, "AIFC", 4)))
			return detail::readAiff(f, !std::memcmp(hdr + 8, "AIFC", 4), _out, fail);
		if (!f || std::memcmp(hdr, "RIFF", 4) || std::memcmp(hdr + 8, "WAVE", 4)) return fail("not a WAV or AIFF file");
		uint16_t fmt = 0, ch = 0, bits = 0;
		uint32_t rate = 0;
		while (f)
		{
			char id[4];
			uint32_t len = 0;
			f.read(id, 4);
			f.read(reinterpret_cast<char*>(&len), 4);
			if (!f) break;
			if (!std::memcmp(id, "fmt ", 4))
			{
				if (len < 16) return fail("broken fmt chunk");
				std::vector<char> b(len);
				f.read(b.data(), len);
				if (len & 1) f.seekg(1, std::ios::cur);
				std::memcpy(&fmt, &b[0], 2);
				std::memcpy(&ch, &b[2], 2);
				std::memcpy(&rate, &b[4], 4);
				std::memcpy(&bits, &b[14], 2);
				if (fmt == 0xFFFE && len >= 26) std::memcpy(&fmt, &b[24], 2);
			}
			else if (!std::memcmp(id, "data", 4))
			{
				if (!ch || !rate) return fail("data before fmt");
				if (fmt != 1 && fmt != 3) return fail("unsupported sample format (PCM or float only)");
				const size_t bps = bits / 8;
				const bool ok = (fmt == 1 && (bits == 16 || bits == 24 || bits == 32)) || (fmt == 3 && (bits == 32 || bits == 64));
				if (!ok) return fail("unsupported bit depth");
				std::vector<uint8_t> raw(len);
				f.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(len));
				const size_t n = static_cast<size_t>(f.gcount()) / (bps * ch);
				_out.rate = rate;
				_out.channels.assign(ch, std::vector<float>(n));
				for (size_t i = 0; i < n; ++i)
					for (size_t c = 0; c < ch; ++c)
					{
						const uint8_t* p = &raw[(i * ch + c) * bps];
						float v = 0;
						if (fmt == 3 && bits == 32) std::memcpy(&v, p, 4);
						else if (fmt == 3) { double d; std::memcpy(&d, p, 8); v = static_cast<float>(d); }
						else if (bits == 16) v = static_cast<float>(static_cast<int16_t>(p[0] | p[1] << 8)) / 32768.0f;
						else if (bits == 24) v = static_cast<float>(static_cast<int32_t>(static_cast<uint32_t>(p[0] << 8 | p[1] << 16 | p[2] << 24)) >> 8) / 8388608.0f;
						else { int32_t s; std::memcpy(&s, p, 4); v = static_cast<float>(static_cast<double>(s) / 2147483648.0); }
						_out.channels[c][i] = v;
					}
				return n > 0 || fail("no samples");
			}
			else f.seekg(len + (len & 1), std::ios::cur);
		}
		return fail("no data chunk");
	}

	inline bool write(const std::string& _path, const Audio& _in)
	{
		std::ofstream f(_path, std::ios::binary);
		if (!f || _in.channels.empty()) return false;
		auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
		auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
		const uint16_t ch = static_cast<uint16_t>(_in.channels.size());
		const uint32_t rate = static_cast<uint32_t>(_in.rate + 0.5);
		const size_t n = _in.frames();
		const uint32_t dataLen = static_cast<uint32_t>(n * ch * 4);
		f.write("RIFF", 4); u32(36 + dataLen); f.write("WAVE", 4);
		f.write("fmt ", 4); u32(16); u16(3); u16(ch); u32(rate); u32(rate * ch * 4); u16(static_cast<uint16_t>(ch * 4)); u16(32);
		f.write("data", 4); u32(dataLen);
		std::vector<float> inter(n * ch);
		for (size_t i = 0; i < n; ++i)
			for (size_t c = 0; c < ch; ++c) inter[i * ch + c] = _in.channels[c][i];
		f.write(reinterpret_cast<const char*>(inter.data()), static_cast<std::streamsize>(dataLen));
		return static_cast<bool>(f);
	}
}
