package {
	import flash.net.SharedObject;

	/** 2026-12-18, Big Pixel Racing: `bestPositions[1] = []; bestPositions[2] = [];` (index 0 is a hole) is saved and read
	 * back; Flash keeps the hole, so `for each` over it skips it. The save wrote the hole as undefined and the next run's
	 * `for each (var row:Array in bestPositions) row[4]` read undefined: TypeError #1009, the game never got to its race. */
	public class T_SaveSparseArray {
		public static function run():void {
			var a:Array = [];
			a[1] = [];
			a[2] = [7];
			a[4] = undefined;
			var text:String = SharedObject.encode(a);
			var b:Array = SharedObject.decode(text, [0]);
			trace(b.length, b.hasOwnProperty(0), b.hasOwnProperty(1), b.hasOwnProperty(3), b.hasOwnProperty(4));
			var seen:int = 0;
			for each (var row:* in b) {
				seen++;
			}
			trace("items", seen);
			trace(b[2][0]);
			// an older save: a hole was written as "u" and is read as an item
			var old:Array = SharedObject.decode("a3:ud1;f", [0]);
			trace(old.length, old.hasOwnProperty(0));
		}
	}
}
