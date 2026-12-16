// The AS3 top-level RegExp written in AS3 (ECMA-262 15.10 with the AS3 flags g i m s x): a parser
// to a node tree and a backtracking matcher. Also the RegExp work of String.match / replace /
// search / split (emit.py routes those calls here when the argument is a RegExp).
//
// Nodes (Arrays): [0 = kind, ...]
//   CHAR  [1, code]                 ANY   [2]              CLASS [3, ranges[], negate]
//   BOL   [4]  EOL [5]  WORDB [6]  NWORDB [7]               BACKREF [8, group]
//   GROUP [9, alternatives[[node...]...], capture index or -1, look: 0 none 1 ahead 2 not ahead]
//   REPEAT [10, node, min, max (-1 = no limit), greedy]
package
{
	public dynamic class RegExp
	{
		public var source:String;
		public var global:Boolean;
		public var ignoreCase:Boolean;
		public var multiline:Boolean;
		public var dotall:Boolean;
		public var extended:Boolean;
		public var lastIndex:int = 0;

		private var _tree:Array;        // alternatives of the whole pattern
		private var _groups:int = 0;
		private var _p:int;             // parser position
		private var _s:String;          // the subject while matching
		private var _caps:Array;        // [start, end] per group while matching

		public function RegExp(re:* = undefined, flags:String = "")
		{
			if (re is RegExp) {
				var r:RegExp = re as RegExp;
				// Flash: no flags when one RegExp is made from another (Error #1100)
				if (flags != null && flags != "")
					throw new Error("Error #1100: Cannot supply flags when constructing one RegExp from another.", 1100);
				init(r.source, r.flagText());
			} else
				init(re === undefined ? "(?:)" : String(re), flags == null ? "" : flags);
		}

		private function flagText():String
		{
			return (global ? "g" : "") + (ignoreCase ? "i" : "") + (multiline ? "m" : "") + (dotall ? "s" : "") + (extended ? "x" : "");
		}

		private function init(pattern:String, flags:String):void
		{
			source = pattern;
			global = flags.indexOf("g") >= 0;
			ignoreCase = flags.indexOf("i") >= 0;
			multiline = flags.indexOf("m") >= 0;
			dotall = flags.indexOf("s") >= 0;
			extended = flags.indexOf("x") >= 0;
			_p = 0;
			_groups = 0;
			var src:String = pattern;
			if (extended) { // x: white space and # comments outside classes are not part of the pattern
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
				src = out;
			}
			_s = src;
			_tree = parseAlternatives();
		}

		public function toString():String
		{
			return "/" + source + "/" + flagText();
		}

		// ---- parser --------------------------------------------------------------------------------
		private function peek():String { return _s.charAt(_p); }
		private function atEnd():Boolean { return _p >= _s.length; }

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
				var close:int = _s.indexOf("}", _p);
				var body:String = close > 0 ? _s.substring(_p + 1, close) : "";
				if (close > 0 && isCount(body)) {
					var parts:Array = body.split(",");
					min = int(parts[0]);
					max = parts.length == 1 ? min : (parts[1] == "" ? -1 : int(parts[1]));
					_p = close + 1;
				}
			}
			if (min == -2)
				return atom;
			var greedy:Boolean = true;
			if (!atEnd() && peek() == "?") { greedy = false; _p++; }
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
			var c:String = _s.charAt(_p++);
			if (c == ".") return [2];
			if (c == "^") return [4];
			if (c == "$") return [5];
			if (c == "[") return parseClass();
			if (c == "(") {
				var look:int = 0, capture:int = -1;
				if (_s.substr(_p, 2) == "?:") _p += 2;
				else if (_s.substr(_p, 2) == "?=") { _p += 2; look = 1; }
				else if (_s.substr(_p, 2) == "?!") { _p += 2; look = 2; }
				else if (_s.substr(_p, 2) == "?P" || _s.substr(_p, 2) == "?<") { // named group: (?P<name>...) / (?<name>...)
					var gt:int = _s.indexOf(">", _p);
					// no ">": the pattern is broken; go to its end (with -1 the position went back to 0
					// and the whole parse began again for ever)
					_p = gt >= 0 ? gt + 1 : _s.length;
					capture = ++_groups;
				} else capture = ++_groups;
				var alts:Array = parseAlternatives();
				if (!atEnd() && peek() == ")") _p++;
				return [9, alts, capture, look];
			}
			if (c == "\\") return parseEscape(false);
			return [1, c.charCodeAt(0)];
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
			if (e == "x") { var h:int = parseInt(_s.substr(_p, 2), 16); _p += 2; return h; }
			if (e == "u") { var u:int = parseInt(_s.substr(_p, 4), 16); _p += 4; return u; }
			return e.charCodeAt(0);
		}

		private function parseEscape(inClass:Boolean):Array
		{
			var e:String = _s.charAt(_p++);
			if (e == "c") {
				// \cA: the control character (ECMA-262 CharacterEscape: ControlLetter)
				if (_p < _s.length) {
					var nc:String = _s.charAt(_p);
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
					oct += _s.charAt(_p++);
				return [1, parseInt(oct, 8)];
			}
			if (e == "x" || e == "u") {
				// \xHH / \uHHHH; an incomplete one is an identity escape: x / u, then the text as it is
				// (Ruffle regress, non-unicode mode)
				var need:int = e == "x" ? 2 : 4;
				var hx:String = _s.substr(_p, need);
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
					while (!atEnd() && peek() >= "0" && peek() <= "9" && int(n + peek()) <= _groups) n += _s.charAt(_p++);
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
				var c:String = _s.charAt(_p++);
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
				if (peek() == "-" && _s.charAt(_p + 1) != "]" && _p + 1 < _s.length) {
					_p++;
					var c2:String = _s.charAt(_p++);
					hi = c2 == "\\" ? parseEscape(true)[1] : c2.charCodeAt(0);
				}
				ranges.push(lo, hi);
			}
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

		// ---- matcher ------------------------------------------------------------------------------
		// The simple case folding of Unicode (BMP), generated from Unicode's CaseFolding data
		// (python: str.casefold): ranges of [start, end, kind, delta] - kind 0: c + delta, 1: the
		// even/odd upper/lower pair (c & ~1) | 1, 2: the pair the other way (c + 1) & ~1.
		// U+0130 folds to i (the Turkish reading); ASCII and Latin-1 are handled before it.
		private static const FOLD:Array = [
			256,302,1,0,304,304,0,-199,306,310,1,0,313,327,
			2,0,330,374,1,0,376,376,0,-121,377,381,2,0,
			383,383,0,-268,385,385,0,210,386,388,1,0,390,390,
			0,206,391,391,2,0,393,394,0,205,395,395,2,0,
			398,398,0,79,399,399,0,202,400,400,0,203,401,401,
			2,0,403,403,0,205,404,404,0,207,406,406,0,211,
			407,407,0,209,408,408,1,0,412,412,0,211,413,413,
			0,213,415,415,0,214,416,420,1,0,422,422,0,218,
			423,423,2,0,425,425,0,218,428,428,1,0,430,430,
			0,218,431,431,2,0,433,434,0,217,435,437,2,0,
			439,439,0,219,440,440,1,0,444,444,1,0,452,452,
			0,2,453,453,2,0,455,455,0,2,456,456,1,0,
			458,458,0,2,459,475,2,0,478,494,1,0,497,497,
			0,2,498,500,1,0,502,502,0,-97,503,503,0,-56,
			504,542,1,0,544,544,0,-130,546,562,1,0,570,570,
			0,10795,571,571,2,0,573,573,0,-163,574,574,0,10792,
			577,577,2,0,579,579,0,-195,580,580,0,69,581,581,
			0,71,582,590,1,0,837,837,0,116,880,882,1,0,
			886,886,1,0,895,895,0,116,902,902,0,38,904,906,
			0,37,908,908,0,64,910,911,0,63,913,929,0,32,
			931,939,0,32,962,962,1,0,975,975,0,8,976,976,
			0,-30,977,977,0,-25,981,981,0,-15,982,982,0,-22,
			984,1006,1,0,1008,1008,0,-54,1009,1009,0,-48,1012,1012,
			0,-60,1013,1013,0,-64,1015,1015,2,0,1017,1017,0,-7,
			1018,1018,1,0,1021,1023,0,-130,1024,1039,0,80,1040,1071,
			0,32,1120,1152,1,0,1162,1214,1,0,1216,1216,0,15,
			1217,1229,2,0,1232,1326,1,0,1329,1366,0,48,4256,4293,
			0,7264,4295,4295,0,7264,4301,4301,0,7264,5112,5117,0,-8,
			7296,7296,0,-6222,7297,7297,0,-6221,7298,7298,0,-6212,7299,7300,
			0,-6210,7301,7301,0,-6211,7302,7302,0,-6204,7303,7303,0,-6180,
			7304,7304,0,35267,7305,7305,2,0,7312,7354,0,-3008,7357,7359,
			0,-3008,7680,7828,1,0,7835,7835,0,-58,7840,7934,1,0,
			7944,7951,0,-8,7960,7965,0,-8,7976,7983,0,-8,7992,7999,
			0,-8,8008,8013,0,-8,8025,8025,0,-8,8027,8027,0,-8,
			8029,8029,0,-8,8031,8031,0,-8,8040,8047,0,-8,8120,8121,
			0,-8,8122,8123,0,-74,8126,8126,0,-7173,8136,8139,0,-86,
			8152,8153,0,-8,8154,8155,0,-100,8168,8169,0,-8,8170,8171,
			0,-112,8172,8172,0,-7,8184,8185,0,-128,8186,8187,0,-126,
			8486,8486,0,-7517,8490,8490,0,-8383,8491,8491,0,-8262,8498,8498,
			0,28,8544,8559,0,16,8579,8579,2,0,9398,9423,0,26,
			11264,11311,0,48,11360,11360,1,0,11362,11362,0,-10743,11363,11363,
			0,-3814,11364,11364,0,-10727,11367,11371,2,0,11373,11373,0,-10780,
			11374,11374,0,-10749,11375,11375,0,-10783,11376,11376,0,-10782,11378,11378,
			1,0,11381,11381,2,0,11390,11391,0,-10815,11392,11490,1,0,
			11499,11501,2,0,11506,11506,1,0,42560,42604,1,0,42624,42650,
			1,0,42786,42798,1,0,42802,42862,1,0,42873,42875,2,0,
			42877,42877,0,-35332,42878,42886,1,0,42891,42891,2,0,42893,42893,
			0,-42280,42896,42898,1,0,42902,42920,1,0,42922,42922,0,-42308,
			42923,42923,0,-42319,42924,42924,0,-42315,42925,42925,0,-42305,42926,42926,
			0,-42308,42928,42928,0,-42258,42929,42929,0,-42282,42930,42930,0,-42261,
			42931,42931,0,928,42932,42946,1,0,42948,42948,0,-48,42949,42949,
			0,-42307,42950,42950,0,-35384,42951,42953,2,0,42955,42955,0,-42343,
			42956,42956,1,0,42960,42960,1,0,42966,42970,1,0,42972,42972,
			0,-42561,42997,42997,2,0,43888,43967,0,-38864,65313,65338,0,32
		];

		private static function fold(c:int):int
		{
			if (c >= 65 && c <= 90) return c + 32;
			if (c >= 192 && c <= 222 && c != 215) return c + 32;
			if (c < 0x100) return c;
			var lo:int = 0, hi:int = int(FOLD.length / 4) - 1;
			while (lo <= hi) {
				var mid:int = (lo + hi) >> 1;
				var at:int = mid * 4;
				if (c < FOLD[at]) {
					hi = mid - 1;
				} else if (c > FOLD[at + 1]) {
					lo = mid + 1;
				} else {
					var k:int = FOLD[at + 2];
					if (k == 1) return (c & ~1) | 1;
					if (k == 2) return (c + 1) & ~1;
					return c + FOLD[at + 3];
				}
			}
			return c;
		}

		// ignoreCase, two strings: each character folded (a backreference: ECMA-262 canonicalization)
		private static function sameFolded(a:String, b:String):Boolean
		{
			if (a.length != b.length) return false;
			for (var i:int = 0; i < a.length; i++)
				if (fold(a.charCodeAt(i)) != fold(b.charCodeAt(i))) return false;
			return true;
		}

		private function inClass(node:Array, c:int):Boolean
		{
			var r:Array = node[1];
			var hit:Boolean = false;
			for (var i:int = 0; i < r.length && !hit; i += 2) {
				if (c >= r[i] && c <= r[i + 1]) hit = true;
				else if (ignoreCase) {
					var f:int = fold(c);
					// the upper form of c too: a class written with capitals ([É]) and c lower case
					var u:int = c >= 97 && c <= 122 ? c - 32 : (c >= 224 && c <= 254 && c != 247 ? c - 32 : c);
					// and the range's own folded ends (Latin Extended-A: [Ā] takes ā), only when the range
					// folds as a whole (the same width): [@-Z] folds to 64..122, which would take [ \ ] ^ _ `
					var lo:int = fold(r[i]), hi:int = fold(r[i + 1]);
					var whole:Boolean = hi - lo == r[i + 1] - r[i];
					if ((f >= r[i] && f <= r[i + 1]) || (u >= r[i] && u <= r[i + 1]) || (whole && f >= lo && f <= hi)) hit = true;
				}
			}
			return hit != node[2];
		}

		private function isWord(i:int):Boolean
		{
			if (i < 0 || i >= _s.length) return false;
			var c:int = _s.charCodeAt(i);
			return (c >= 48 && c <= 57) || (c >= 65 && c <= 90) || (c >= 97 && c <= 122) || c == 95;
		}

		private function isLineEnd(c:int):Boolean
		{
			return c == 10 || c == 13 || c == 0x2028 || c == 0x2029;
		}

		// does node match one step at pos? the end position, or -1 (single-width nodes only)
		private function single(node:Array, pos:int):int
		{
			var k:int = node[0];
			if (k == 1) {
				if (pos >= _s.length) return -1;
				var c:int = _s.charCodeAt(pos);
				return (c == node[1] || (ignoreCase && fold(c) == fold(node[1]))) ? pos + 1 : -1;
			}
			if (k == 2) return (pos < _s.length && (dotall || !isLineEnd(_s.charCodeAt(pos)))) ? pos + 1 : -1;
			if (k == 3) return (pos < _s.length && inClass(node, _s.charCodeAt(pos))) ? pos + 1 : -1;
			return -2; // not a single-width node
		}

		// matches seq[i..] at pos, then calls next(pos); the end position or -1
		private function matchSeq(seq:Array, i:int, pos:int, next:Function):int
		{
			if (i >= seq.length)
				return next(pos);
			var node:Array = seq[i];
			var k:int = node[0];
			var s:int = single(node, pos);
			if (s != -2)
				return s < 0 ? -1 : matchSeq(seq, i + 1, s, next);
			var self:RegExp = this;
			if (k == 4) {
				if (pos == 0 || (multiline && isLineEnd(_s.charCodeAt(pos - 1)))) return matchSeq(seq, i + 1, pos, next);
				return -1;
			}
			if (k == 5) {
				if (pos == _s.length || (multiline && isLineEnd(_s.charCodeAt(pos)))) return matchSeq(seq, i + 1, pos, next);
				return -1;
			}
			if (k == 6 || k == 7) {
				var b:Boolean = isWord(pos - 1) != isWord(pos);
				return (b == (k == 6)) ? matchSeq(seq, i + 1, pos, next) : -1;
			}
			if (k == 8) {
				var cap:Array = _caps[node[1]];
				if (cap == null || cap[0] < 0) return matchSeq(seq, i + 1, pos, next);
				var text:String = _s.substring(cap[0], cap[1]);
				var here:String = _s.substr(pos, text.length);
				if (ignoreCase ? !sameFolded(here, text) : here != text) return -1;
				return matchSeq(seq, i + 1, pos + text.length, next);
			}
			if (k == 9)
				return matchGroup(node, pos, function(p:int):int { return self.matchSeq(seq, i + 1, p, next); });
			if (k == 10)
				return matchRepeat(node, 0, pos, -1, function(p:int):int { return self.matchSeq(seq, i + 1, p, next); });
			return -1;
		}

		private function matchGroup(node:Array, pos:int, next:Function):int
		{
			var alts:Array = node[1];
			var capture:int = node[2];
			var look:int = node[3];
			var self:RegExp = this;
			if (look != 0) {
				var saved:Array = copyCaps();
				var found:Boolean = false;
				for (var a:int = 0; a < alts.length && !found; a++)
					if (matchSeq(alts[a], 0, pos, function(p:int):int { return p; }) >= 0)
						found = true;
				if (look == 2) _caps = saved;
				if (found != (look == 1)) { _caps = saved; return -1; }
				return next(pos);
			}
			for (var i:int = 0; i < alts.length; i++) {
				var before:Array = capture >= 0 ? _caps[capture] : null;
				var r:int = matchSeq(alts[i], 0, pos, function(p:int):int {
					var old:Array = capture >= 0 ? self._caps[capture] : null;
					if (capture >= 0) self._caps[capture] = [pos, p];
					var e:int = next(p);
					if (e < 0 && capture >= 0) self._caps[capture] = old;
					return e;
				});
				if (r >= 0) return r;
				if (capture >= 0) _caps[capture] = before;
			}
			return -1;
		}

		private function matchRepeat(node:Array, count:int, pos:int, lastPos:int, next:Function):int
		{
			var min:int = node[2], max:int = node[3], greedy:Boolean = node[4];
			var self:RegExp = this;
			var canMore:Boolean = (max < 0 || count < max) && pos != lastPos; // an empty step does not repeat
			var mine:Array = captureIndices(node[1], []); // the groups inside: reset at each iteration (ECMA-262)
			var more:Function = function():int {
				var saved:Array = self.copyCaps(); // a failed iteration gives the captures of the last one back
				for (var k:int = 0; k < mine.length; k++) self._caps[mine[k]] = null;
				var r:int = self.matchSeq([node[1]], 0, pos, function(p:int):int { return self.matchRepeat(node, count + 1, p, pos, next); });
				if (r < 0) self._caps = saved;
				return r;
			};
			if (count < min) {
				var saved2:Array = copyCaps();
				for (var k2:int = 0; k2 < mine.length; k2++) _caps[mine[k2]] = null;
				var r2:int = (max < 0 || count < max) ? matchSeq([node[1]], 0, pos, function(p:int):int { return self.matchRepeat(node, count + 1, p, -1, next); }) : -1;
				if (r2 < 0) _caps = saved2;
				return r2;
			}
			if (greedy) {
				if (canMore) {
					var r:int = more();
					if (r >= 0) return r;
				}
				return next(pos);
			}
			var e:int = next(pos);
			if (e >= 0) return e;
			return canMore ? more() : -1;
		}

		// the capture group numbers inside a node (a quantified atom resets them each time)
		private function captureIndices(node:Array, out:Array):Array
		{
			if (node == null) return out;
			if (node[0] == 9) {
				if (node[2] >= 0) out.push(node[2]);
				var alts:Array = node[1];
				for (var i:int = 0; i < alts.length; i++)
					for (var j:int = 0; j < alts[i].length; j++) captureIndices(alts[i][j], out);
			} else if (node[0] == 10) {
				captureIndices(node[1], out);
			}
			return out;
		}

		private function copyCaps():Array
		{
			var c:Array = [];
			for (var i:int = 0; i < _caps.length; i++) c.push(_caps[i] == null ? null : [_caps[i][0], _caps[i][1]]);
			return c;
		}

		// the first match at or after `from`: [start, end, caps] or null
		private function run(s:String, from:int):Array
		{
			_s = s;
			for (var start:int = from; start <= s.length; start++) {
				_caps = [];
				for (var g:int = 0; g <= _groups; g++) _caps.push(null);
				var end:int = -1;
				for (var a:int = 0; a < _tree.length && end < 0; a++)
					end = matchSeq(_tree[a], 0, start, function(p:int):int { return p; });
				if (end >= 0)
					return [start, end, _caps];
			}
			return null;
		}

		private function result(s:String, m:Array):Array
		{
			var out:Array = [s.substring(m[0], m[1])];
			for (var g:int = 1; g <= _groups; g++) {
				var c:Array = m[2][g];
				out.push(c == null ? undefined : s.substring(c[0], c[1]));
			}
			// as Flash (and ECMA-262): the match Array also has the match's place and the input
			out.index = m[0];
			out.input = s;
			return out;
		}

		// ---- AS3 API --------------------------------------------------------------------------------
		public function exec(str:String = ""):Object
		{
			if (str == null)
				str = "null";
			var from:int = global ? lastIndex : 0;
			if (from > str.length) { lastIndex = 0; return null; }
			var m:Array = run(str, from);
			if (m == null) { if (global) lastIndex = 0; return null; }
			if (global) lastIndex = m[1] == m[0] && m[1] == from ? m[1] : m[1];
			return result(str, m);
		}

		public function test(str:String = ""):Boolean
		{
			return exec(str) != null;
		}

		// String.match(re)
		public static function stringMatch(s:String, re:RegExp):Array
		{
			if (!re.global) {
				var one:Object = re.exec(s);
				return one == null ? null : one as Array;
			}
			var all:Array = [];
			var from:int = 0;
			while (from <= s.length) {
				var m:Array = re.run(s, from);
				if (m == null) break;
				all.push(s.substring(m[0], m[1]));
				from = m[1] > m[0] ? m[1] : m[1] + 1;
			}
			re.lastIndex = 0;
			return all; /* an empty Array, not null, when nothing matched (Flash: Ruffle string.rs) */
		}

		// String.search(re)
		public static function stringSearch(s:String, re:RegExp):int
		{
			var m:Array = re.run(s, 0);
			return m == null ? -1 : m[0];
		}

		// String.replace(re, String with $& $1..$99 $` $' $$ | Function(match, groups..., index, input))
		public static function stringReplace(s:String, re:RegExp, repl:*):String
		{
			var out:String = "";
			var from:int = 0;
			var last:int = 0;
			while (from <= s.length) {
				var m:Array = re.run(s, from);
				if (m == null) break;
				out += s.substring(last, m[0]);
				var r:Array = re.result(s, m);
				if (repl is Function) {
					var args:Array = r.slice();
					args.push(m[0], s);
					out += String((repl as Function).apply(null, args));
				} else
					out += expand(String(repl), r, s, m[0], m[1]);
				last = m[1];
				if (!re.global) break;
				from = m[1] > m[0] ? m[1] : m[1] + 1;
				if (m[1] == m[0] && m[0] < s.length) { out += s.charAt(m[0]); last = m[0] + 1; }
			}
			re.lastIndex = 0;
			return out + s.substring(last);
		}

		private static function expand(t:String, r:Array, s:String, start:int, end:int):String
		{
			var out:String = "";
			for (var i:int = 0; i < t.length; i++) {
				var c:String = t.charAt(i);
				if (c != "$" || i + 1 >= t.length) { out += c; continue; }
				var d:String = t.charAt(i + 1);
				if (d == "$") { out += "$"; i++; }
				else if (d == "&") { out += r[0]; i++; }
				else if (d == "`") { out += s.substring(0, start); i++; }
				else if (d == "'") { out += s.substring(end); i++; }
				else if (d >= "0" && d <= "9") {
					var n:int = int(d);
					var len:int = 1;
					if (i + 2 < t.length && t.charAt(i + 2) >= "0" && t.charAt(i + 2) <= "9" && int(t.substr(i + 1, 2)) < r.length) { n = int(t.substr(i + 1, 2)); len = 2; }
					if (n > 0 && n < r.length) { out += r[n] === undefined ? "" : r[n]; i += len; }
					else out += c;
				} else out += c;
			}
			return out;
		}

		// String.split(re, limit)
		// Flash's split with a RegExp (avmplus RegExpObject::split and StringClass::_split; Ruffle's regexp.rs split,
		// which SWFRecomp-CC's avm2_regexp.c ports, agrees on Ruffle's string_split test): the scan stops at the
		// first match of nothing, wherever it is, so a match of nothing never splits ("abc".split(/x*/) and
		// "abc".split(/(?=b)/) are ["abc"]); an empty source splits every character; an empty String is [""]
		// whatever the RegExp; and the limit stops the captures of one match but not the scan, so
		// "aXXbXXc".split(/(X)X/, 2) has 3 pieces, as in Flash (T_SplitRegExp)
		public static function stringSplit(s:String, re:RegExp, limit:uint = 0x7FFFFFFF):Array
		{
			var out:Array = [];
			if (limit == 0)
				return out;
			if (s.length == 0)
				return [""];
			if (re.source.length == 0) {
				for (var i:int = 0; i < s.length && out.length < limit; i++)
					out.push(s.charAt(i));
				return out;
			}
			var start:int = 0;
			while (true) {
				var m:Array = re.run(s, start);
				if (m == null || m[1] == m[0])
					break;
				out.push(s.substring(start, m[0]));
				if (out.length >= limit)
					break;
				for (var g:int = 1; g < m[2].length; g++) {
					out.push(m[2][g] == null ? undefined : s.substring(m[2][g][0], m[2][g][1]));
					if (out.length >= limit)
						break;
				}
				start = m[1];
			}
			if (out.length < limit)
				out.push(s.substring(start));
			return out;
		}
	}
}
