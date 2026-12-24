package
{
	// 2026-12-24, Alter: 2200 for..in loops a frame over short Arrays, each with a new list of the places 0, 1, 2 ...; full Arrays
	// of one length share it now (as3rt.c any_keys). Nothing a loop does may be seen by the next one
	public class T_ForInShared
	{
		private static function look(what:String, a:*):void
		{
			var out:Array = [];
			for (var k:* in a)
				out.push(k, typeof k, a[k]);
			trace(what, out.length, out);
		}

		public static function run():void
		{
			var a:Array = ["a", "b", "c"];
			look("full", a);
			for (var none:* in [])
				trace("never", none);
			// longer and shorter inside the loop
			for (var i:* in a) {
				if (a.length < 6)
					a.push("more" + i);
				trace("grows", i, a.length);
			}
			look("six", a);
			for (i in a) {
				a.length = 2;
				trace("shrinks", i, a.length);
			}
			look("two", a);
			look("another of three", [7, 8, 9]);
			// loops inside each other, over the same length
			var b:Array = [1, 2];
			var sum:String = "";
			for (var x:* in a)
				for (var y:* in b)
					sum += x + "" + y + " ";
			trace(sum + "end");
			// the loop's variable is changed
			for (var z:* in b) {
				z = z + 10;
				trace("changed", z);
			}
			look("as before", b);
			// not full, with a name of its own, far away
			var holes:Array = [1, 2, 3];
			delete holes[1];
			look("a hole", holes);
			holes[1] = undefined;
			look("filled", holes);
			var named:Array = [5];
			named["who"] = "me";
			look("named", named);
			var v:Vector.<int> = new <int>[4, 5];
			look("Vector", v);
			var numbers:Array = [];
			for (var n:int = 0; n < 70; n++)
				numbers[n] = n;
			var seen:int = 0;
			for (var q:* in numbers)
				seen += q;
			trace("seventy", seen);
		}
	}
}
