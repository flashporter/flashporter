// The AS3 top-level RegExp written in AS3 (ECMA-262 15.10 with the AS3 flags g i m s x): a parser
// to a node tree (RegExpParser.as) and a backtracking matcher (case folding: UnicodeFold.as). Also the
// RegExp work of String.match / replace / search / split (emit.py routes those calls here when the
// argument is a RegExp).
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

		private var _tree:Array;        // alternatives of the whole pattern (RegExpParser.as)
		private var _groups:int = 0;
		private var _s:String;          // the subject while matching
		private var _caps:Array;        // [start, end] per group while matching

		// Flash (Ruffle's regexp_constr test): new RegExp() has the source "" (toString "//"); flags given when one
		// RegExp is made from another, even "", are a TypeError #1100 (T_RegExpCtor)
		public function RegExp(re:* = undefined, flags:* = undefined)
		{
			if (re is RegExp) {
				var r:RegExp = re as RegExp;
				if (flags !== undefined)
					throw new TypeError("Error #1100: Cannot supply flags when constructing one RegExp from another.", 1100);
				init(r.source, r.flagText());
			} else
				init(re === undefined ? "" : String(re), flags === undefined || flags === null ? "" : String(flags));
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
			var parser:RegExpParser = new RegExpParser(pattern, extended);
			_tree = parser.tree;
			_groups = parser.groups;
		}

		public function toString():String
		{
			return "/" + source + "/" + flagText();
		}

		// ---- matcher ------------------------------------------------------------------------------
		private function inClass(node:Array, c:int):Boolean
		{
			var r:Array = node[1];
			var hit:Boolean = false;
			for (var i:int = 0; i < r.length && !hit; i += 2) {
				if (c >= r[i] && c <= r[i + 1]) hit = true;
				else if (ignoreCase) {
					var f:int = UnicodeFold.fold(c);
					// the upper form of c too: a class written with capitals ([É]) and c lower case
					var u:int = c >= 97 && c <= 122 ? c - 32 : (c >= 224 && c <= 254 && c != 247 ? c - 32 : c);
					// and the range's own folded ends (Latin Extended-A: [Ā] takes ā), only when the range
					// folds as a whole (the same width): [@-Z] folds to 64..122, which would take [ \ ] ^ _ `
					var lo:int = UnicodeFold.fold(r[i]), hi:int = UnicodeFold.fold(r[i + 1]);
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
				return (c == node[1] || (ignoreCase && UnicodeFold.fold(c) == UnicodeFold.fold(node[1]))) ? pos + 1 : -1;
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
				if (ignoreCase ? !UnicodeFold.sameFolded(here, text) : here != text) return -1;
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
			if (global) lastIndex = m[1] == m[0] ? m[1] + 1 : m[1];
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
