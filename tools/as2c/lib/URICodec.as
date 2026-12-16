// The work of the top-level escape / unescape / encodeURI(Component) / decodeURI(Component)
// (ECMA-262 15.1.3 and the AS3 escape rules); not an AS3 class. Strings are UTF-16 units: encodeURI turns a
// surrogate pair into one 4-byte UTF-8 character, and decodeURI makes one again for a character above U+FFFF (audit YM7).
package
{
	public class URICodec
	{
		private static const HEX:String = "0123456789ABCDEF";

		private static function hex2(b:int):String
		{
			return "%" + HEX.charAt((b >> 4) & 15) + HEX.charAt(b & 15);
		}

		// escape: keeps A-Z a-z 0-9 @ - _ . * + /; other characters below 256 as %XX, the rest as %uXXXX
		public static function escape(s:String):String
		{
			var out:String = "";
			for (var i:int = 0; i < s.length; i++) {
				var c:int = s.charCodeAt(i);
				var ch:String = s.charAt(i);
				if ((c >= 48 && c <= 57) || (c >= 65 && c <= 90) || (c >= 97 && c <= 122) || "@-_.*+/".indexOf(ch) >= 0)
					out += ch;
				else if (c < 256)
					out += hex2(c);
				else
					out += "%u" + HEX.charAt((c >> 12) & 15) + HEX.charAt((c >> 8) & 15) + HEX.charAt((c >> 4) & 15) + HEX.charAt(c & 15);
			}
			return out;
		}

		private static function hexValue(s:String):int
		{
			var v:int = 0;
			for (var i:int = 0; i < s.length; i++) {
				var d:int = "0123456789abcdef".indexOf(s.charAt(i).toLowerCase());
				if (d < 0)
					return -1;
				v = v * 16 + d;
			}
			return v;
		}

		public static function unescape(s:String):String
		{
			var out:String = "";
			var i:int = 0;
			while (i < s.length) {
				var ch:String = s.charAt(i);
				if (ch == "%") {
					if (s.charAt(i + 1) == "u" && i + 5 < s.length + 0 && hexValue(s.substr(i + 2, 4)) >= 0 && s.substr(i + 2, 4).length == 4) {
						out += String.fromCharCode(hexValue(s.substr(i + 2, 4)));
						i += 6;
						continue;
					}
					if (s.substr(i + 1, 2).length == 2 && hexValue(s.substr(i + 1, 2)) >= 0) {
						out += String.fromCharCode(hexValue(s.substr(i + 1, 2)));
						i += 3;
						continue;
					}
				}
				out += ch;
				i++;
			}
			return out;
		}

		// UTF-8 bytes as %XX, except the characters in `keep` and A-Z a-z 0-9
		public static function encode(s:String, keep:String):String
		{
			var out:String = "";
			for (var i:int = 0; i < s.length; i++) {
				var c:int = s.charCodeAt(i);
				var ch:String = s.charAt(i);
				if ((c >= 48 && c <= 57) || (c >= 65 && c <= 90) || (c >= 97 && c <= 122) || (c < 128 && keep.indexOf(ch) >= 0))
					out += ch;
				else if (c < 0x80)
					out += hex2(c);
				else if (c < 0x800)
					out += hex2(0xC0 | (c >> 6)) + hex2(0x80 | (c & 63));
				else if (c >= 0xD800 && c <= 0xDFFF) {
					// a surrogate pair is ONE character, 4 UTF-8 bytes (each half was encoded alone: audit,
					// T_AuditLib); a lone half is Flash's URIError
					var low:int = i + 1 < s.length ? s.charCodeAt(i + 1) : 0;
					if (c > 0xDBFF || low < 0xDC00 || low > 0xDFFF)
						throw new URIError("Error #1052: Invalid URI passed to encodeURI function.", 1052);
					var cp:int = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
					out += hex2(0xF0 | (cp >> 18)) + hex2(0x80 | ((cp >> 12) & 63)) + hex2(0x80 | ((cp >> 6) & 63)) + hex2(0x80 | (cp & 63));
					i++;
				} else
					out += hex2(0xE0 | (c >> 12)) + hex2(0x80 | ((c >> 6) & 63)) + hex2(0x80 | (c & 63));
			}
			return out;
		}

		// %XX sequences as UTF-8, except bytes that decode to a character in `reserved`
		public static function decode(s:String, reserved:String):String
		{
			var out:String = "";
			var i:int = 0;
			while (i < s.length) {
				var ch:String = s.charAt(i);
				if (ch != "%") {
					out += ch;
					i++;
					continue;
				}
				var b:int = hexValue(s.substr(i + 1, 2));
				if (b < 0 || s.substr(i + 1, 2).length < 2)
					throw new URIError("Error #1052: Invalid URI passed to decodeURI function.", 1052);
				var n:int = b < 0x80 ? 0 : b < 0xE0 ? 1 : b < 0xF0 ? 2 : 3;
				var c:int = n == 0 ? b : n == 1 ? b & 0x1F : n == 2 ? b & 0x0F : b & 0x07;
				var start:int = i;
				i += 3;
				for (var k:int = 0; k < n; k++) {
					var cb:int = s.charAt(i) == "%" ? hexValue(s.substr(i + 1, 2)) : -1;
					if (cb < 0x80 || cb > 0xBF)
						throw new URIError("Error #1052: Invalid URI passed to decodeURI function.", 1052);
					c = (c << 6) | (cb & 63);
					i += 3;
				}
				// a character outside the BMP (4 bytes) is a surrogate pair in AS3's UTF-16 strings
				var decoded:String = c > 0xFFFF ? String.fromCharCode(0xD800 + ((c - 0x10000) >> 10), 0xDC00 + ((c - 0x10000) & 0x3FF))
					: String.fromCharCode(c);
				out += (n == 0 && reserved.indexOf(decoded) >= 0) ? s.substring(start, i) : decoded;
			}
			return out;
		}
	}
}
