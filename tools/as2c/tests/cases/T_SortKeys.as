package
{
	// Array.sortOn / sort with NUMERIC: the numbers are read once an item (as3rt.c sort_by_keys); the order is that of a stable
	// sort by a compare function: equal and missing keys, several fields, DESCENDING, RETURNINDEXEDARRAY, UNIQUESORT, getters
	public class T_SortKeys
	{
		private var _v:Number;
		public static var reads:int = 0;

		public function T_SortKeys(v:Number = 0)
		{
			_v = v;
		}

		public function get v():Number
		{
			reads++;
			return _v;
		}

		private static function names(a:Array):String
		{
			var s:String = "";
			for (var i:int = 0; i < a.length; i++)
				s += (i > 0 ? "," : "") + a[i].n;
			return s;
		}

		public static function run():void
		{
			var seed:int = 7;
			var a:Array = [], b:Array = [];
			for (var i:int = 0; i < 200; i++) {
				seed = (seed * 1103 + 12345) % 65536;
				var o:Object = {n: i, z: seed % 23, t: (seed >> 5) % 7 - 3};
				a.push(o);
				b.push(o);
			}
			a.sortOn("z", Array.NUMERIC);
			b.sort(function(p:Object, q:Object):Number { return p.z - q.z; });
			trace(names(a) == names(b), a[0].z, a[199].z);
			a.sortOn(["t", "z"], [Array.NUMERIC | Array.DESCENDING, Array.NUMERIC]);
			b.sort(function(p:Object, q:Object):Number { return p.t != q.t ? q.t - p.t : p.z - q.z; });
			trace(names(a) == names(b), a[0].t, a[199].t);
			a.sortOn(["z", "n"], Array.NUMERIC | Array.DESCENDING);
			b.sort(function(p:Object, q:Object):Number { return p.z != q.z ? q.z - p.z : q.n - p.n; });
			trace(names(a) == names(b));
			var few:Array = [{n: "a", z: 5}, {n: "b", z: 1}, {n: "c", z: "3"}, {n: "d", z: 1}];
			trace(few.sortOn("z", Array.NUMERIC | Array.RETURNINDEXEDARRAY), names(few));
			trace(!few.sortOn("z", Array.NUMERIC | Array.UNIQUESORT), names(few));
			trace(names(few.sortOn("z", Array.NUMERIC)));
			trace([10, 9, 1, 100, -4].sort(Array.NUMERIC), [10, 9, 1, 100].sort(Array.NUMERIC | Array.DESCENDING));
			trace([10, 9, 1, 100].sort());
			var made:Array = [];
			for (i = 0; i < 40; i++)
				made.push(new T_SortKeys((i * 17) % 40));
			made.sortOn("v", Array.NUMERIC);
			var ordered:Boolean = true;
			trace(reads >= 40);
			for (i = 0; i < 40; i++)
				ordered = ordered && made[i].v == i;
			trace(ordered);
		}
	}
}
