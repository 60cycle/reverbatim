#pragma once
// Minimal JSON: enough to store a fit. Numbers are written and read with the classic "C" locale
// whatever the host has set (a plugin host may set a comma locale).
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <locale>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace reverbatim::json
{
	struct Value
	{
		enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
		bool b = false;
		double num = 0;
		std::string str;
		std::vector<Value> arr;
		std::map<std::string, Value> obj;

		static Value number(double _v) { Value v; v.type = Type::Number; v.num = _v; return v; }
		static Value boolean(bool _v) { Value v; v.type = Type::Bool; v.b = _v; return v; }
		static Value string(std::string _v) { Value v; v.type = Type::String; v.str = std::move(_v); return v; }
		static Value array() { Value v; v.type = Type::Array; return v; }
		static Value object() { Value v; v.type = Type::Object; return v; }

		Value& operator[](const std::string& _k) { type = Type::Object; return obj[_k]; }
		const Value* find(const std::string& _k) const
		{
			auto it = obj.find(_k);
			return it == obj.end() ? nullptr : &it->second;
		}
		double getNumber(const std::string& _k, double _def) const
		{
			const Value* v = find(_k);
			return v && v->type == Type::Number ? v->num : _def;
		}
		std::string getString(const std::string& _k, const std::string& _def = {}) const
		{
			const Value* v = find(_k);
			return v && v->type == Type::String ? v->str : _def;
		}
		std::vector<double> getNumbers(const std::string& _k) const
		{
			std::vector<double> r;
			if (const Value* v = find(_k); v && v->type == Type::Array)
				for (const auto& e : v->arr) r.push_back(e.num);
			return r;
		}
		template <typename C> static Value numbers(const C& _c)
		{
			Value v = array();
			for (auto x : _c) v.arr.push_back(number(static_cast<double>(x)));
			return v;
		}
	};

	inline void writeString(std::ostringstream& _o, const std::string& _s)
	{
		_o << '"';
		for (char c : _s)
		{
			switch (c)
			{
			case '"': _o << "\\\""; break;
			case '\\': _o << "\\\\"; break;
			case '\n': _o << "\\n"; break;
			case '\t': _o << "\\t"; break;
			case '\r': _o << "\\r"; break;
			default:
				if (static_cast<unsigned char>(c) < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); _o << b; }
				else _o << c;
			}
		}
		_o << '"';
	}

	inline void write(std::ostringstream& _o, const Value& _v, int _indent, int _depth)
	{
		auto nl = [&](int _d) { if (_indent >= 0) { _o << '\n'; for (int i = 0; i < _d * _indent; ++i) _o << ' '; } };
		switch (_v.type)
		{
		case Value::Type::Null: _o << "null"; break;
		case Value::Type::Bool: _o << (_v.b ? "true" : "false"); break;
		case Value::Type::Number:
			if (_v.num != _v.num || _v.num - _v.num != 0) _o << "null";	// NaN / inf
			else _o << _v.num;
			break;
		case Value::Type::String: writeString(_o, _v.str); break;
		case Value::Type::Array:
		{
			// arrays of numbers stay on one line
			bool flat = true;
			for (const auto& e : _v.arr) flat = flat && e.type == Value::Type::Number;
			_o << '[';
			for (size_t i = 0; i < _v.arr.size(); ++i)
			{
				if (i) _o << (flat ? ", " : ",");
				if (!flat) nl(_depth + 1);
				write(_o, _v.arr[i], _indent, _depth + 1);
			}
			if (!flat && !_v.arr.empty()) nl(_depth);
			_o << ']';
			break;
		}
		case Value::Type::Object:
		{
			_o << '{';
			bool first = true;
			for (const auto& [k, e] : _v.obj)
			{
				if (!first) _o << ',';
				first = false;
				nl(_depth + 1);
				writeString(_o, k);
				_o << (_indent >= 0 ? ": " : ":");
				write(_o, e, _indent, _depth + 1);
			}
			if (!_v.obj.empty()) nl(_depth);
			_o << '}';
			break;
		}
		}
	}

	inline std::string stringify(const Value& _v, int _indent = 1)
	{
		std::ostringstream o;
		o.imbue(std::locale::classic());
		o.precision(17);	// exact round trip of a double
		write(o, _v, _indent, 0);
		return o.str();
	}

	class Parser
	{
	public:
		explicit Parser(const std::string& _s) : m_s(_s) {}

		bool parse(Value& _out)
		{
			if (!value(_out)) return false;
			ws();
			return m_i == m_s.size();
		}

	private:
		void ws() { while (m_i < m_s.size() && (m_s[m_i] == ' ' || m_s[m_i] == '\n' || m_s[m_i] == '\r' || m_s[m_i] == '\t')) ++m_i; }
		bool lit(const char* _w)
		{
			const size_t n = std::char_traits<char>::length(_w);
			if (m_s.compare(m_i, n, _w) != 0) return false;
			m_i += n;
			return true;
		}
		bool str(std::string& _out)
		{
			if (m_s[m_i] != '"') return false;
			++m_i;
			while (m_i < m_s.size() && m_s[m_i] != '"')
			{
				char c = m_s[m_i++];
				if (c == '\\' && m_i < m_s.size())
				{
					const char e = m_s[m_i++];
					switch (e)
					{
					case 'n': c = '\n'; break;
					case 't': c = '\t'; break;
					case 'r': c = '\r'; break;
					case 'b': c = '\b'; break;
					case 'f': c = '\f'; break;
					case 'u':
					{
						// four hex digits and nothing else: a damaged file is answered with false, not with an exception
						if (m_i + 4 > m_s.size()) return false;
						unsigned cp = 0;
						for (int k = 0; k < 4; ++k)
						{
							const char h = m_s[m_i++];
							if (h >= '0' && h <= '9') cp = cp * 16 + static_cast<unsigned>(h - '0');
							else if (h >= 'a' && h <= 'f') cp = cp * 16 + static_cast<unsigned>(h - 'a' + 10);
							else if (h >= 'A' && h <= 'F') cp = cp * 16 + static_cast<unsigned>(h - 'A' + 10);
							else return false;
						}
						if (cp < 0x80) _out += static_cast<char>(cp);
						else if (cp < 0x800) { _out += static_cast<char>(0xC0 | (cp >> 6)); _out += static_cast<char>(0x80 | (cp & 0x3F)); }
						else { _out += static_cast<char>(0xE0 | (cp >> 12)); _out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); _out += static_cast<char>(0x80 | (cp & 0x3F)); }
						continue;
					}
					default: c = e;
					}
				}
				_out += c;
			}
			if (m_i >= m_s.size()) return false;
			++m_i;
			return true;
		}
		bool value(Value& _v)
		{
			ws();
			if (m_i >= m_s.size()) return false;
			const char c = m_s[m_i];
			if (c == '{')
			{
				_v = Value::object();
				++m_i;
				ws();
				if (m_i < m_s.size() && m_s[m_i] == '}') { ++m_i; return true; }
				while (true)
				{
					ws();
					std::string k;
					if (m_i >= m_s.size() || !str(k)) return false;
					ws();
					if (m_i >= m_s.size() || m_s[m_i] != ':') return false;
					++m_i;
					if (!value(_v.obj[k])) return false;
					ws();
					if (m_i < m_s.size() && m_s[m_i] == ',') { ++m_i; continue; }
					if (m_i < m_s.size() && m_s[m_i] == '}') { ++m_i; return true; }
					return false;
				}
			}
			if (c == '[')
			{
				_v = Value::array();
				++m_i;
				ws();
				if (m_i < m_s.size() && m_s[m_i] == ']') { ++m_i; return true; }
				while (true)
				{
					_v.arr.emplace_back();
					if (!value(_v.arr.back())) return false;
					ws();
					if (m_i < m_s.size() && m_s[m_i] == ',') { ++m_i; continue; }
					if (m_i < m_s.size() && m_s[m_i] == ']') { ++m_i; return true; }
					return false;
				}
			}
			if (c == '"') { _v.type = Value::Type::String; return str(_v.str); }
			if (lit("true")) { _v = Value::boolean(true); return true; }
			if (lit("false")) { _v = Value::boolean(false); return true; }
			if (lit("null")) { _v = Value(); return true; }
			size_t j = m_i;
			while (j < m_s.size() && (std::isdigit(static_cast<unsigned char>(m_s[j])) || m_s[j] == '-' || m_s[j] == '+' || m_s[j] == '.' || m_s[j] == 'e' || m_s[j] == 'E')) ++j;
			if (j == m_i) return false;
			std::istringstream in(m_s.substr(m_i, j - m_i));
			in.imbue(std::locale::classic());
			double d = 0;
			in >> d;
			if (in.fail()) return false;
			_v = Value::number(d);
			m_i = j;
			return true;
		}

		const std::string& m_s;
		size_t m_i = 0;
	};

	inline bool parse(const std::string& _s, Value& _out) { return Parser(_s).parse(_out); }

	// float arrays travel as base64 of little-endian float32
	inline std::string base64Floats(const std::vector<float>& _v)
	{
		static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
		const auto* p = reinterpret_cast<const uint8_t*>(_v.data());
		const size_t n = _v.size() * 4;
		std::string out;
		out.reserve((n + 2) / 3 * 4);
		for (size_t i = 0; i < n; i += 3)
		{
			const uint32_t a = p[i], b = i + 1 < n ? p[i + 1] : 0, c = i + 2 < n ? p[i + 2] : 0;
			const uint32_t t = a << 16 | b << 8 | c;
			out += tbl[t >> 18 & 63];
			out += tbl[t >> 12 & 63];
			out += i + 1 < n ? tbl[t >> 6 & 63] : '=';
			out += i + 2 < n ? tbl[t & 63] : '=';
		}
		return out;
	}

	inline std::vector<float> floatsFromBase64(const std::string& _s)
	{
		auto dec = [](char c) -> int
		{
			if (c >= 'A' && c <= 'Z') return c - 'A';
			if (c >= 'a' && c <= 'z') return c - 'a' + 26;
			if (c >= '0' && c <= '9') return c - '0' + 52;
			if (c == '+') return 62;
			if (c == '/') return 63;
			return -1;
		};
		std::vector<uint8_t> bytes;
		uint32_t acc = 0;
		int bits = 0;
		for (char c : _s)
		{
			const int d = dec(c);
			if (d < 0) continue;
			acc = acc << 6 | static_cast<uint32_t>(d);
			bits += 6;
			if (bits >= 8) { bits -= 8; bytes.push_back(static_cast<uint8_t>(acc >> bits & 0xFF)); }
		}
		std::vector<float> out(bytes.size() / 4);
		std::memcpy(out.data(), bytes.data(), out.size() * 4);
		return out;
	}
}
