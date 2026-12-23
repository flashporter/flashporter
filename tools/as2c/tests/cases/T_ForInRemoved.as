package
{
	import flash.utils.Dictionary;

	// 2026-12-23, Immortall's collision loop: `for (i in children)` while a child takes itself out of the list.
	// Flash Player's loop does not visit what is gone; ours walked a copy of the keys, read children[last] as
	// null and stopped the whole frame with an Error #1009.
	public class T_ForInRemoved
	{
		public static function run():void
		{
			var list:Array = ["a", "b", "c", "d"];
			var seen:String = "";
			for (var i:* in list)
			{
				seen += i + list[i] + " ";
				if (list[i] == "b")
				{
					list.splice(i, 1);
				}
			}
			trace(seen, list.length);

			var o:Object = {};
			o.one = 1;
			var count:int = 0;
			o.two = 2;
			o.three = 3;
			for (var k:String in o)
			{
				count++;
				delete o.one;
				delete o.two;
				delete o.three;
			}
			trace("object", count);

			// an entry taken out and set again is there
			o.x = 1;
			for (k in o)
			{
				delete o[k];
				o[k] = 5;
				trace(k, o[k]);
			}

			var d:Dictionary = new Dictionary();
			var a:Object = {n: 1}, b:Object = {n: 2};
			d[a] = 1;
			d[b] = 2;
			count = 0;
			for (var key:Object in d)
			{
				count++;
				delete d[key == a ? b : a];
			}
			trace("dictionary", count);

			// inside another loop, and with continue
			var rows:Array = [1, 2, 3];
			var cells:Array = [1, 2, 3];
			var steps:String = "";
			for (var r:* in rows)
			{
				for (var c:* in cells)
				{
					if (c == 0)
					{
						continue;
					}
					steps += r + "" + c + " ";
					cells.pop();
				}
			}
			trace(steps + ".");
		}
	}
}
