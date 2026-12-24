package
{
	// An Array of Flash is sparse: an item far past the others costs one item, not a row of empty places. Battle Panic (2026-12-24) finds
	// neighbours in Arrays with the key (x << 11) | y, made anew again and again: 17 MB each time, and the game ended for want of memory.
	// The values follow the AS3 rules (ECMA-262 15.4) and were not checked in a Flash Player; a loop's order is not a rule, so it is sorted.
	public class T_ArrayFar
	{
		private static function grid(n:int):Array
		{
			var a:Array = [];
			for (var i:int = 0; i < n; i++)
			{
				a[((1000 + i) << 11) | (1024 - i)] = [i];
			}
			return a;
		}

		public static function run():void
		{
			var i:int, k:*, v:*, s:Array, sum:int = 0;
			// many such Arrays, each read around its items
			for (i = 0; i < 40; i++)
			{
				var g:Array = grid(20);
				for (var j:int = 0; j < 20; j++)
				{
					sum += g[((1000 + j) << 11) | (1024 - j)][0];
					if (g[((1000 + j) << 11) | (1023 - j)] != undefined || g[(((1000 + j) << 11) | (1024 - j)) - 2048] != null)
					{
						trace("an item that is not there");
					}
				}
			}
			trace(sum, g.length == ((1019 << 11) | 1005) + 1);
			// far first, then the row, then between the two, then written again
			var a:Array = [];
			a[1000000] = "far";
			a[0] = "a";
			a[1] = "b";
			a[500000] = "mid";
			a[1000000] = "far2";
			trace(a.length, a[0], a[1], a[2], a[500000], a[1000000], a[999999], a[1000001]);
			trace(500000 in a, 500001 in a, "1000000" in a, a.hasOwnProperty("2"), a.hasOwnProperty(1000000));
			s = [];
			for (k in a) { s.push(k); }
			s.sort(Array.NUMERIC);
			trace(s);
			s = [];
			for each (v in a) { s.push(v); }
			s.sort();
			trace(s);
			// null, undefined and delete
			a[600000] = null;
			a[700000] = undefined;
			trace(a[600000], a[700000], 600000 in a, 700000 in a, 800000 in a);
			delete a[500000];
			trace(a.length, a[500000], 500000 in a);
			a[500000] = 5;
			trace(a[500000], 500000 in a);
			// a loop that takes them away
			var seen:int = 0;
			for (k in a) { seen++; delete a[1000000]; delete a[500000]; delete a[600000]; delete a[700000]; delete a[0]; delete a[1]; }
			trace(seen, a.length);
			// the functions that need them all
			var b:Array = [1, 2];
			b[70000] = 3;
			trace(b.indexOf(3), b.lastIndexOf(3), b.length, b.slice(69999).length, b.concat([4]).length, [0].concat(b).length);
			b = [1, 2];
			b[70000] = 3;
			trace(b.push(4), b[70000], b[70001], b.pop(), b.pop(), b.length, b.shift(), b[0], b.length);
			b = [2, 1];
			b[70000] = 3;
			b.unshift(9);
			trace(b[70001], b.length);
			b.sort();
			trace(b[0], b[1], b[2], b[3], b[4], b.length);
			b = [2, 1];
			b[70000] = 3;
			b.reverse();
			trace(b[0], b[70000], b[69999]);
			b = [2, 1];
			b[70000] = 3;
			trace(b.splice(70000, 1), b.length, b.join("").length);
			var calls:int = 0;
			b = [];
			b[70000] = 3;
			b.forEach(function (item:*, at:int, all:Array):void { if (item != undefined) { calls += at; } });
			trace(calls);
			// the length
			b = [7];
			b[90000] = 1;
			b[100000] = 2;
			b.length = 95000;
			trace(b.length, b[90000], b[100000], b[0]);
			b = [7];
			b[90000] = 1;
			b.length = 5;
			trace(b.length, b[90000], b[0]);
			b[90000] = 4;
			b.length = 200000;
			trace(b.length, b[90000]);
			b.length = 0;
			trace(b.length, b[0], b[90000]);
			// the row grows up to the far item; and filled from its end
			b = [];
			b[40000] = "end";
			for (i = 0; i < 40000; i++) { b[i] = i; }
			trace(b.length, b[39999], b[40000], b[40001]);
			b[40001] = "next";
			trace(b.length, b[40001]);
			b = [];
			for (i = 99999; i >= 0; i--) { b[i] = i; }
			sum = 0;
			for (i = 0; i < 100000; i++) { sum += b[i] == i ? 1 : 0; }
			trace(b.length, sum);
			// far places on both sides of the last one kept in a table
			b = [];
			b[3000000000] = "x";
			b[50000] = "y";
			trace(b.length, b[50000], b[3000000000]);
			b.length = 60000;
			trace(b.length, b[50000], b[3000000000]);
		}
	}
}
