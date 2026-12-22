// The AS3 top-level RegExp written in AS3 (ECMA-262 15.10 with the AS3 flags g i m s x): a parser
// to a node tree (RegExpParser.as), a compiler to a flat program and a backtracking matcher (case folding: UnicodeFold.as). Also the
// RegExp work of String.match / replace / search / split (emit.py routes those calls here when the
// argument is a RegExp).
//
// Nodes (Arrays): [0 = kind, ...]
//   CHAR  [1, code]                 ANY   [2]              CLASS [3, ranges[], negate]
//   BOL   [4]  EOL [5]  WORDB [6]  NWORDB [7]               BACKREF [8, group]
//   GROUP [9, alternatives[[node...]...], capture index or -1, look: 0 none 1 ahead 2 not ahead 3 behind 4 not behind 5 atomic]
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
		private var _firstLit:String = null;
		private var _bolOnly:Boolean = false;
		private var _names:Array;       // name, group, name, group...
		private var _valid:Boolean = true; // a broken pattern matches nothing (Flash: PCRE does not compile it)
		private var _code:Vector.<int>; // the program (compileNode)
		private var _classes:Array;     // the CLASS nodes the program names
		private var _loops:int = 0;
		// while matching:
		private var _s:String;          // the subject
		private var _len:int = 0;
		private var _stack:Vector.<int>; // choices and old register values (push)
		private var _sp:int = 0;
		private var _reg:Vector.<int>;  // start and end of each group, where each open group began, two per loop
		private var _gaveUp:Boolean = false;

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
			_names = parser.names;
			_valid = !parser.broken;
			_loops = 0;
			_classes = [];
			_code = new Vector.<int>();
			if (_valid) {
				compileAlts(_tree);
				_code.push(0);
			}
			_firstLit = null;
			_bolOnly = false;
			if (_tree.length == 1) {
				var seq:Array = _tree[0];
				if (seq.length > 0 && !multiline && seq[0][0] == 4) {
					_bolOnly = true;
				}
				if (!ignoreCase && seq.length > 0 && seq[0][0] == 1 && seq[0][1] > 0 && seq[0][1] < 0x80) {
					var lit:String = "";
					for (var li:int = 0; li < seq.length && seq[li][0] == 1 && seq[li][1] > 0 && seq[li][1] < 0x80; li++) {
						lit += String.fromCharCode(seq[li][1]);
					}
					_firstLit = lit;
				}
			}
		}

		public function toString():String
		{
			return "/" + source + "/" + flagText();
		}

		// ---- compiler: the node tree -> _code -------------------------------------------------------
		// The matcher ran over the tree by calling itself for every character: /^a*$/ on 32768 characters
		// overflowed the stack (2026-12-19; the 3DS main stack is 1 MB). It now runs a flat program with its own
		// stack of choices, so the depth no longer follows the length of the text (T_RegExpLong).
		//
		// Instructions (ints):
		//   0 END                       the pattern (or the body of a look / atomic group) matched
		//   1 CHAR code   2 ANY 0   3 CLASS index   4 FOLDED code      one character (two ints each)
		//   5 BOL   6 EOL   7 WORDB   8 NWORDB
		//   9 BACKREF group             10 SPLIT other (tries what follows first)   11 JUMP to
		//  12 OPEN group                13 CLOSE group
		//  14 RUN min max greedy, then one character instruction        a repeated single character
		//  15 LOOP reg min max greedy exit, then 16 MORE reg min firstGroup lastGroup, the body, 11 JUMP to the LOOP
		//  17 ENTER reg                a loop begins: no iteration yet
		//  18 LOOK kind end minWidth maxWidth, then the body and 0 END    kind: 1 ahead 2 not ahead 3 behind 4 not behind 5 atomic
		private function add(a:int, b:int):void
		{
			_code.push(a);
			_code.push(b);
		}

		private function compileAlts(alts:Array):void
		{
			var ends:Array = [];
			for (var i:int = 0; i < alts.length; i++) {
				var split:int = -1;
				if (i + 1 < alts.length) {
					split = _code.length + 1;
					add(10, 0);
				}
				var seq:Array = alts[i];
				for (var j:int = 0; j < seq.length; j++) {
					compileNode(seq[j]);
				}
				if (split >= 0) {
					ends.push(_code.length + 1);
					add(11, 0);
					_code[split] = _code.length;
				}
			}
			for (var e:int = 0; e < ends.length; e++) {
				_code[ends[e]] = _code.length;
			}
		}

		private function compileNode(node:Array):void
		{
			var k:int = node[0];
			if (k == 1) {
				if (ignoreCase) {
					add(4, UnicodeFold.fold(node[1]));
				} else {
					add(1, node[1]);
				}
			} else if (k == 2) {
				add(2, 0);
			} else if (k == 3) {
				add(3, _classes.length);
				_classes.push(node);
			} else if (k >= 4 && k <= 7) {
				_code.push(k + 1);
			} else if (k == 8) {
				add(9, node[1]);
			} else if (k == 9) {
				if (node[3] != 0) {
					var look:int = _code.length;
					add(18, node[3]);
					add(0, groupWidth(node, false));
					_code.push(groupWidth(node, true));
					compileAlts(node[1]);
					_code.push(0);
					_code[look + 2] = _code.length;
				} else if (node[2] >= 0) {
					add(12, node[2]);
					compileAlts(node[1]);
					add(13, node[2]);
				} else {
					compileAlts(node[1]);
				}
			} else if (k == 10) {
				compileRepeat(node);
			}
		}

		private function compileRepeat(node:Array):void
		{
			var atom:Array = node[1];
			if (node[3] == 0) {
				return;
			}
			if (atom[0] <= 3) {
				add(14, node[2]);
				add(node[3], node[4] ? 1 : 0);
				compileNode(atom);
				return;
			}
			var reg:int = _loops * 2 + (_groups + 1) * 3;
			_loops++;
			add(17, reg);
			var loop:int = _code.length;
			add(15, reg);
			add(node[2], node[3]);
			add(node[4] ? 1 : 0, 0);
			add(16, reg);
			var inside:Array = captureIndices(atom, []);
			_code.push(node[2]);
			add(inside.length > 0 ? inside[0] : 1, inside.length > 0 ? inside[inside.length - 1] : 0);
			compileNode(atom);
			add(11, loop);
			_code[loop + 5] = _code.length;
		}

		// the least or the most characters a node takes (-1: no limit), so that a look-behind tries only the starts
		// that can end here
		private function nodeWidth(node:Array, most:Boolean):int
		{
			var k:int = node[0];
			if (k <= 3) {
				return 1;
			}
			if (k == 8) {
				return most ? -1 : 0;
			}
			if (k == 9) {
				return node[3] != 0 && node[3] != 5 ? 0 : groupWidth(node, most);
			}
			if (k == 10) {
				var one:int = nodeWidth(node[1], most);
				if (one == 0) {
					return 0;
				}
				var times:int = most ? node[3] : node[2];
				return one < 0 || times < 0 || (times > 0 && one > 0x3FFFFFFF / times) ? (most ? -1 : 0x3FFFFFFF) : one * times;
			}
			return 0;
		}

		private function groupWidth(node:Array, most:Boolean):int
		{
			var alts:Array = node[1];
			var out:int = -2;
			for (var i:int = 0; i < alts.length; i++) {
				var sum:int = 0;
				for (var j:int = 0; j < alts[i].length && sum >= 0; j++) {
					var w:int = nodeWidth(alts[i][j], most);
					sum = w < 0 ? -1 : (sum > 0x3FFFFFFF - w ? (most ? -1 : 0x3FFFFFFF) : sum + w);
				}
				if (most && sum < 0) {
					return -1;
				}
				if (out == -2 || (most ? sum > out : sum < out)) {
					out = sum;
				}
			}
			return out;
		}

		// the capture group numbers inside a node, in order (a quantified atom resets them each time)
		private function captureIndices(node:Array, out:Array):Array
		{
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

		// does the character at pos fit the one-character instruction at pc?
		private function one(pc:int, pos:int):Boolean
		{
			if (pos >= _len) {
				return false;
			}
			var c:int = _s.charCodeAt(pos);
			var op:int = _code[pc];
			if (op == 1) {
				return c == _code[pc + 1];
			}
			if (op == 4) {
				return c == _code[pc + 1] || UnicodeFold.fold(c) == _code[pc + 1];
			}
			if (op == 3) {
				return inClass(_classes[_code[pc + 1]], c);
			}
			return dotall || !isLineEnd(c);
		}

		// The stack holds pairs of ints: [pc, pos] goes on at pc from pos, [-1 - r, old] gives register r its old value
		// back, and [RETRY - pc of a RUN, pos] takes one character less (or more) there; it has a second pair under it
		// ([limit, 0]). A plain choice may go on at a RUN too, so the two have to look different (T_RegExpMore, line 2).
		private static const RETRY:int = -0x40000000;

		private function push(a:int, b:int):void
		{
			if (_sp + 2 > _stack.length) {
				_stack.push(a);
				_stack.push(b);
			} else {
				_stack[_sp] = a;
				_stack[_sp + 1] = b;
			}
			_sp += 2;
		}

		private function setReg(r:int, v:int):void
		{
			push(-1 - r, _reg[r]);
			_reg[r] = v;
		}

		// drops the choices above base and keeps the register values to give back (a look that matched, an atomic group)
		private function cut(base:int):void
		{
			var keep:Array = [];
			while (_sp > base) {
				_sp -= 2;
				if (_stack[_sp] <= RETRY) {
					_sp -= 2;
				} else if (_stack[_sp] < 0) {
					keep.push(_stack[_sp], _stack[_sp + 1]);
				}
			}
			for (var i:int = keep.length - 2; i >= 0; i -= 2) {
				push(keep[i], keep[i + 1]);
			}
		}

		// gives every register changed above base its value back
		private function undo(base:int):void
		{
			while (_sp > base) {
				_sp -= 2;
				if (_stack[_sp] <= RETRY) {
					_sp -= 2;
				} else if (_stack[_sp] < 0) {
					_reg[-1 - _stack[_sp]] = _stack[_sp + 1];
				}
			}
		}

		// runs the program from pc at pos until END: the end position, or -1. Calls itself only for a look or an
		// atomic group, so the depth is that of the pattern. target: where a look-behind has to end (else -1)
		private function go(pc:int, pos:int, target:int):int
		{
			var base:int = _sp;
			while (true) {
				var ok:Boolean = true;
				var op:int = _code[pc];
				if (op <= 4) {
					if (op == 0) {
						if (target < 0 || pos == target) {
							return pos;
						}
						ok = false;
					} else {
						ok = one(pc, pos);
						pos++;
						pc += 2;
					}
				} else if (op == 14) {
					var min:int = _code[pc + 1], max:int = _code[pc + 2];
					var limit:int = max < 0 || max > _len - pos ? _len : pos + max;
					var least:int = pos + min;
					var greedy:Boolean = _code[pc + 3] == 1;
					var stop:int = greedy ? limit : least;
					if (least > _len) {
						ok = false;
					} else {
						while (pos < stop && one(pc + 4, pos)) {
							pos++;
						}
						if (pos < least) {
							ok = false;
						} else {
							if (greedy ? pos > least : pos < limit) {
								push(greedy ? least : limit, 0);
								push(RETRY - pc, pos);
							}
							pc += 6;
						}
					}
				} else if (op == 10) {
					push(_code[pc + 1], pos);
					pc += 2;
				} else if (op == 11) {
					pc = _code[pc + 1];
				} else if (op == 12) {
					setReg((_groups + 1) * 2 + _code[pc + 1], pos);
					pc += 2;
				} else if (op == 13) {
					var g:int = _code[pc + 1];
					setReg(g * 2, _reg[(_groups + 1) * 2 + g]);
					setReg(g * 2 + 1, pos);
					pc += 2;
				} else if (op == 17) {
					setReg(_code[pc + 1], 0);
					setReg(_code[pc + 1] + 1, -1);
					pc += 2;
				} else if (op == 15) {
					var count:int = _reg[_code[pc + 1]];
					if (count < _code[pc + 2]) {
						pc += 6;
					} else if ((_code[pc + 3] < 0 || count < _code[pc + 3]) && pos != _reg[_code[pc + 1] + 1]) { // an empty step does not repeat
						if (_code[pc + 4] == 1) {
							push(_code[pc + 5], pos);
							pc += 6;
						} else {
							push(pc + 6, pos);
							pc = _code[pc + 5];
						}
					} else {
						pc = _code[pc + 5];
					}
				} else if (op == 16) {
					var r:int = _code[pc + 1];
					var done:int = _reg[r];
					setReg(r + 1, done < _code[pc + 2] ? -1 : pos);
					setReg(r, done + 1);
					for (var c:int = _code[pc + 3]; c <= _code[pc + 4]; c++) { // the groups inside begin again (ECMA-262)
						if (_reg[c * 2] >= 0) {
							setReg(c * 2, -1);
						}
					}
					pc += 5;
				} else if (op == 5) {
					ok = pos == 0 || (multiline && isLineEnd(_s.charCodeAt(pos - 1)));
					pc++;
				} else if (op == 6) {
					ok = pos == _len || (multiline && isLineEnd(_s.charCodeAt(pos)));
					pc++;
				} else if (op == 7 || op == 8) {
					ok = (isWord(pos - 1) != isWord(pos)) == (op == 7);
					pc++;
				} else if (op == 9) {
					var b:int = _code[pc + 1];
					if (b <= _groups && _reg[b * 2] >= 0) {
						var text:String = _s.substring(_reg[b * 2], _reg[b * 2 + 1]);
						var here:String = _s.substr(pos, text.length);
						ok = ignoreCase ? UnicodeFold.sameFolded(here, text) : here == text;
						pos += text.length;
					}
					pc += 2;
				} else { // 18 LOOK
					var kind:int = _code[pc + 1];
					var before:int = _sp;
					var end:int = -1;
					if (kind == 3 || kind == 4) {
						var last:int = _code[pc + 4] < 0 || _code[pc + 4] > pos ? 0 : pos - _code[pc + 4];
						for (var from:int = pos - _code[pc + 3]; from >= last && end < 0; from--) {
							end = go(pc + 5, from, pos);
						}
					} else {
						end = go(pc + 5, pos, -1);
					}
					if (kind == 2 || kind == 4) {
						undo(before);
						ok = end < 0;
					} else {
						ok = end >= 0;
						if (ok) {
							cut(before);
						}
						if (kind == 5) {
							pos = end;
						}
					}
					pc = _code[pc + 2];
				}
				// ADAPTATION: a pattern that keeps this many choices gives up (no match) instead of taking all the memory
				// of a 3DS. Flash's own PCRE has a limit of the same kind.
				if (_sp > 0x100000) {
					_gaveUp = true;
				}
				if (_gaveUp) {
					undo(base);
					return -1;
				}
				if (ok) {
					continue;
				}
				// back to the newest choice
				while (true) {
					if (_sp <= base) {
						return -1;
					}
					_sp -= 2;
					var a:int = _stack[_sp];
					var v:int = _stack[_sp + 1];
					if (a < 0 && a > RETRY) {
						_reg[-1 - a] = v;
						continue;
					}
					pc = a;
					pos = v;
					if (a <= RETRY) {
						a = RETRY - a;
						var edge:int = _stack[_sp - 2];
						_sp -= 2;
						if (_code[a + 3] == 1) {
							pos--;
							if (pos > edge) {
								_sp += 2;
								push(RETRY - a, pos);
							}
						} else {
							if (!one(a + 4, pos)) {
								continue;
							}
							pos++;
							if (pos < edge) {
								_sp += 2;
								push(RETRY - a, pos);
							}
						}
						pc = a + 6;
					}
					break;
				}
			}
			return -1;
		}

		// the first match at or after `from`: [start, end, caps] or null
		private function run(s:String, from:int):Array
		{
			if (!_valid || (_bolOnly && from > 0)) {
				return null;
			}
			_s = s;
			_len = s.length;
			_sp = 0;
			_gaveUp = false;
			if (_stack == null) {
				_stack = new Vector.<int>();
			}
			var registers:int = (_groups + 1) * 3 + _loops * 2;
			if (_reg == null) {
				_reg = new Vector.<int>(registers);
			}
			for (var i:int = 0; i < registers; i++) {
				_reg[i] = -1;
			}
			var found:Array = null;
			var endStart:int = _bolOnly ? 0 : _len;
			for (var start:int = from < 0 ? 0 : from; start <= endStart && !_gaveUp; start++) {
				if (_firstLit != null) {
					var hit:int = s.indexOf(_firstLit, start);
					if (hit < 0 || hit > endStart) {
						break;
					}
					start = hit;
				}
				var end:int = go(0, start, -1);
				if (end >= 0) {
					var caps:Array = [null];
					for (var g:int = 1; g <= _groups; g++) {
						caps.push(_reg[g * 2] < 0 ? null : [_reg[g * 2], _reg[g * 2 + 1]]);
					}
					found = [start, end, caps];
					break;
				}
			}
			if (_stack.length > 1024) { // a long text's choices do not stay with the RegExp
				_stack = null;
			}
			return found;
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
			// and each named group under its name (Flash: /(?P<year>\d+)/ gives result.year)
			for (var n:int = 0; n < _names.length; n += 2)
				out[_names[n]] = out[_names[n + 1]];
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
					/* Flash (AVM2) passes "" for unmatched capture groups to function replacers. */
					for (var ai:int = 1; ai < args.length; ai++) {
						if (args[ai] === undefined) args[ai] = "";
					}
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
