// The parser of the top-level RegExp: a pattern -> the node tree that RegExp's matcher runs (node kinds:
// RegExp.as). Moved out of RegExp.as unchanged (audit SM3, 2026-12-16): the parser keeps its own pattern
// and position, so the matcher's subject is no longer the same field as the pattern being read.
package
{
	public class RegExpParser
	{
		public var tree:Array;          // alternatives of the whole pattern
		public var groups:int = 0;      // capture groups
		public var names:Array = [];    // name, group, name, group...
		// a pattern PCRE (Flash's RegExp) does not compile: a missing ) or ], nothing to repeat, [z-a]... Flash makes
		// the RegExp all the same and it never matches (T_RegExpBroken)
		public var broken:Boolean = false;
		private var _p:int = 0;         // position in the pattern
		private var _pattern:String;

		public function RegExpParser(pattern:String, extended:Boolean)
		{
			_pattern = extended ? stripExtended(pattern) : pattern;
			tree = parseAlternatives();
			if (!atEnd())
				broken = true; // a ) that closes nothing
		}

		// x: white space and # comments outside classes are not part of the pattern
		private static function stripExtended(src:String):String
		{
			var out:String = "";
			var inClass:Boolean = false;
			for (var i:int = 0; i < src.length; i++) {
				var c:String = src.charAt(i);
				if (c == "\\") { out += c + src.charAt(i + 1); i++; continue; }
				if (c == "[") inClass = true;
				else if (c == "]") inClass = false;
				if (!inClass && (c == " " || c == "\t" || c == "\n" || c == "\r")) continue;
				if (!inClass && c == "#") { while (i < src.length && src.charAt(i) != "\n") i++; continue; }
				out += c;
			}
			return out;
		}

		private function peek():String { return _pattern.charAt(_p); }
		private function atEnd():Boolean { return _p >= _pattern.length; }

		private function parseAlternatives():Array
		{
			var alts:Array = [parseSequence()];
			while (!atEnd() && peek() == "|") {
				_p++;
				alts.push(parseSequence());
			}
			return alts;
		}

		private function parseSequence():Array
		{
			var seq:Array = [];
			while (!atEnd() && peek() != "|" && peek() != ")") {
				var atom:Array = parseAtom();
				if (atom == null)
					continue;
				seq.push(parseQuantifier(atom));
			}
			return seq;
		}

		private function parseQuantifier(atom:Array):Array
		{
			if (atEnd())
				return atom;
			var c:String = peek();
			var min:int = -2, max:int = -1;
			if (c == "*") { min = 0; max = -1; _p++; }
			else if (c == "+") { min = 1; max = -1; _p++; }
			else if (c == "?") { min = 0; max = 1; _p++; }
			else if (c == "{") {
				var close:int = _pattern.indexOf("}", _p);
				var body:String = close > 0 ? _pattern.substring(_p + 1, close) : "";
				if (close > 0 && isCount(body)) {
					var parts:Array = body.split(",");
					if (Number(parts[0]) > 65535 || (parts.length > 1 && parts[1] != "" && (Number(parts[1]) > 65535 || Number(parts[1]) < Number(parts[0]))))
						broken = true;
					min = int(parts[0]);
					max = parts.length == 1 ? min : (parts[1] == "" ? -1 : int(parts[1]));
					_p = close + 1;
				}
			}
			if (min == -2)
				return atom;
			var greedy:Boolean = true;
			if (!atEnd() && peek() == "?") { greedy = false; _p++; }
			else if (!atEnd() && peek() == "+") { _p++; return [9, [[[10, atom, min, max, true]]], -1, 5]; } // a++: takes all, gives nothing back
			return [10, atom, min, max, greedy];
		}

		// "3", "3,", "3,5" (the inside of a {n,m} quantifier)
		private static function isCount(b:String):Boolean
		{
			var comma:int = b.indexOf(",");
			var a:String = comma < 0 ? b : b.substring(0, comma);
			var c:String = comma < 0 ? "0" : b.substring(comma + 1);
			if (a.length == 0)
				return false;
			for (var i:int = 0; i < a.length; i++) if (a.charAt(i) < "0" || a.charAt(i) > "9") return false;
			for (i = 0; i < c.length; i++) if (c.charAt(i) < "0" || c.charAt(i) > "9") return false;
			return true;
		}

		private function parseAtom():Array
		{
			var c:String = _pattern.charAt(_p++);
			if (c == ".") return [2];
			if (c == "^") return [4];
			if (c == "$") return [5];
			if (c == "[") return parseClass();
			if (c == "(") {
				var look:int = 0, capture:int = -1;
				if (_pattern.substr(_p, 2) == "?:") _p += 2;
				else if (_pattern.substr(_p, 2) == "?=") { _p += 2; look = 1; }
				else if (_pattern.substr(_p, 2) == "?!") { _p += 2; look = 2; }
				else if (_pattern.substr(_p, 3) == "?<=") { _p += 3; look = 3; }
				else if (_pattern.substr(_p, 3) == "?<!") { _p += 3; look = 4; }
				else if (_pattern.substr(_p, 2) == "?>") { _p += 2; look = 5; }
				else if (_pattern.substr(_p, 2) == "?#") { // a comment
					var stop:int = _pattern.indexOf(")", _p);
					if (stop < 0)
						broken = true;
					_p = stop < 0 ? _pattern.length : stop + 1;
					return null;
				} else if (_pattern.substr(_p, 3) == "?P<" || _pattern.substr(_p, 2) == "?<") { // named group: (?P<name>...) / (?<name>...)
					var lt:int = _pattern.indexOf("<", _p);
					var gt:int = _pattern.indexOf(">", _p);
					// no ">": go to the end (with -1 the position went back to 0 and the whole parse began again for ever)
					var name:String = gt >= 0 ? _pattern.substring(lt + 1, gt) : "";
					if (!isName(name))
						broken = true;
					_p = gt >= 0 ? gt + 1 : _pattern.length;
					capture = ++groups;
					names.push(name, capture);
				} else {
					if (peek() == "?")
						broken = true; // (?i) and the like: not read
					capture = ++groups;
				}
				var alts:Array = parseAlternatives();
				if (!atEnd() && peek() == ")") _p++;
				else broken = true;
				return [9, alts, capture, look];
			}
			if (c == "*" || c == "+" || c == "?") broken = true; // nothing to repeat
			if (c == "\\") return parseEscape(false);
			return [1, c.charCodeAt(0)];
		}

		private static function isName(s:String):Boolean
		{
			for (var i:int = 0; i < s.length; i++) {
				var c:String = s.charAt(i);
				if (!((c >= "a" && c <= "z") || (c >= "A" && c <= "Z") || c == "_" || (i > 0 && c >= "0" && c <= "9")))
					return false;
			}
			return s.length > 0;
		}

		// the ranges of [:alpha:] and the others inside a class (PCRE's, for ASCII), null for an unknown name
		private static function posixClass(name:String):Array
		{
			if (name == "alnum") return [48, 57, 65, 90, 97, 122];
			if (name == "alpha") return [65, 90, 97, 122];
			if (name == "digit") return [48, 57];
			if (name == "lower") return [97, 122];
			if (name == "upper") return [65, 90];
			if (name == "punct") return [33, 47, 58, 64, 91, 96, 123, 126];
			if (name == "space") return [9, 13, 32, 32];
			if (name == "blank") return [9, 9, 32, 32];
			if (name == "xdigit") return [48, 57, 65, 70, 97, 102];
			if (name == "word") return [48, 57, 65, 90, 95, 95, 97, 122];
			if (name == "cntrl") return [0, 31, 127, 127];
			if (name == "print") return [32, 126];
			if (name == "graph") return [33, 126];
			if (name == "ascii") return [0, 127];
			return null;
		}

		private function classEscape(e:String):Array
		{
			// ranges [lo, hi, lo, hi...] for \d \w \s
			if (e == "d") return [48, 57];
			if (e == "w") return [48, 57, 65, 90, 95, 95, 97, 122];
			// \s: ECMA-262 (3rd ed.) WhiteSpace + LineTerminator: TAB VT FF SP NBSP BOM,
			// every other Unicode space separator (<USP>, e.g. U+2003) and the line ends
			if (e == "s") return [9, 13, 32, 32, 160, 160, 0x1680, 0x1680, 0x2000, 0x200A,
				0x2028, 0x2029, 0x202F, 0x202F, 0x205F, 0x205F, 0x3000, 0x3000, 0xFEFF, 0xFEFF];
			return null;
		}

		private function escapeCode(e:String):int
		{
			if (e == "n") return 10;
			if (e == "r") return 13;
			if (e == "t") return 9;
			if (e == "f") return 12;
			if (e == "v") return 11;
			if (e == "0") return 0;
			if (e == "x") { var h:int = parseInt(_pattern.substr(_p, 2), 16); _p += 2; return h; }
			if (e == "u") { var u:int = parseInt(_pattern.substr(_p, 4), 16); _p += 4; return u; }
			return e.charCodeAt(0);
		}

		private function parseEscape(inClass:Boolean):Array
		{
			if (atEnd()) {
				broken = true; // a \ with nothing after it
				return [1, 92];
			}
			var e:String = _pattern.charAt(_p++);
			if (e == "c") {
				// \cA: the control character (ECMA-262 CharacterEscape: ControlLetter)
				if (_p < _pattern.length) {
					var nc:String = _pattern.charAt(_p);
					var up:String = nc.toUpperCase();
					if (up >= "A" && up <= "Z") {
						_p++;
						return [1, up.charCodeAt(0) % 32];
					}
					if (inClass && ((nc >= "0" && nc <= "9") || nc == "_")) {
						_p++;
						return [1, nc.charCodeAt(0) & 31];
					}
				}
				// not a control escape: the backslash and the c are two literal characters (Ruffle/Flash)
				_p--;
				return [1, 92];
			}
			if (e == "0") {
				// \0 and up to two more octal digits (ES3 legacy DecimalEscape): \012 is the line feed
				var oct:String = "0";
				while (oct.length < 3 && !atEnd() && peek() >= "0" && peek() <= "7")
					oct += _pattern.charAt(_p++);
				return [1, parseInt(oct, 8)];
			}
			if (e == "x" || e == "u") {
				// \xHH / \uHHHH; an incomplete one is an identity escape: x / u, then the text as it is
				// (Ruffle regress, non-unicode mode)
				var need:int = e == "x" ? 2 : 4;
				var hx:String = _pattern.substr(_p, need);
				var isHex:Boolean = hx.length == need;
				for (var h:int = 0; h < hx.length && isHex; h++) {
					var hc:String = hx.charAt(h).toLowerCase();
					isHex = (hc >= "0" && hc <= "9") || (hc >= "a" && hc <= "f");
				}
				if (isHex) {
					_p += need;
					return [1, parseInt(hx, 16)];
				}
				return [1, e.charCodeAt(0)];
			}
			var r:Array = classEscape(e.toLowerCase());
			if (r != null)
				return [3, r, e != e.toLowerCase()];
			// \b is the backspace character inside a class, a word boundary outside (ECMA-262 15.10.2.19)
			if (e == "b")
				return inClass ? [1, 8] : [6];
			if (!inClass) {
				if (e == "B") return [7];
				if (e >= "1" && e <= "9") {
					var n:String = e;
					while (!atEnd() && peek() >= "0" && peek() <= "9" && int(n + peek()) <= groups) n += _pattern.charAt(_p++);
					return [8, int(n)];
				}
			}
			return [1, escapeCode(e)];
		}

		private function parseClass():Array
		{
			var negate:Boolean = false;
			if (peek() == "^") { negate = true; _p++; }
			var ranges:Array = [];
			// an empty class is allowed: [] matches nothing, [^] any character (ECMA-262 15.10.2.11);
			// the first ] closes it too (it was read as a member: /[]/ matched a ])
			while (!atEnd() && peek() != "]") {
				var lo:int;
				var c:String = _pattern.charAt(_p++);
				if (c == "[" && peek() == ":") { // [:alpha:]
					var close:int = _pattern.indexOf(":]", _p + 1);
					var not:Boolean = _pattern.charAt(_p + 1) == "^";
					var posix:String = close > 0 ? _pattern.substring(_p + (not ? 2 : 1), close) : "";
					if (isName(posix)) {
						var known:Array = posixClass(posix);
						if (known == null)
							broken = true;
						else
							ranges = ranges.concat(not ? complement(known) : known);
						_p = close + 2;
						continue;
					}
				}
				if (c == "\\") {
					var e:Array = parseEscape(true);
					if (e[0] == 3) {
						if (e[2]) // \D \W \S inside a class: the complement
							ranges = ranges.concat(complement(e[1]));
						else
							ranges = ranges.concat(e[1]);
						continue;
					}
					lo = e[1];
				} else lo = c.charCodeAt(0);
				var hi:int = lo;
				if (peek() == "-" && _pattern.charAt(_p + 1) != "]" && _p + 1 < _pattern.length) {
					_p++;
					var c2:String = _pattern.charAt(_p++);
					if (c2 == "\\") {
						var h:Array = parseEscape(true);
						if (h[0] == 3) { // [a-\d]: the a, the - and the digits
							ranges.push(lo, lo, 45, 45);
							ranges = ranges.concat(h[2] ? complement(h[1]) : h[1]);
							continue;
						}
						hi = h[1];
					} else
						hi = c2.charCodeAt(0);
					if (hi < lo)
						broken = true;
				}
				ranges.push(lo, hi);
			}
			if (atEnd())
				broken = true; // no ]
			_p++; // ]
			return [3, ranges, negate];
		}

		private static function complement(r:Array):Array
		{
			var out:Array = [];
			var from:int = 0;
			var sorted:Array = [];
			for (var i:int = 0; i < r.length; i += 2) sorted.push([r[i], r[i + 1]]);
			sorted.sortOn("0", Array.NUMERIC);
			for (i = 0; i < sorted.length; i++) {
				if (sorted[i][0] > from) out.push(from, sorted[i][0] - 1);
				from = Math.max(from, sorted[i][1] + 1);
			}
			out.push(from, 0xFFFF);
			return out;
		}

	}
}
