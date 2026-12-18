package {
	/** 2026-12-18, Big Pixel Racing's Game.getGameComplete: `bestPositions[1] = []; bestPositions[2] = [];` (index 0 is a
	 * hole), then `for each (var row:Array in bestPositions) if (row[4] != 1) return false;`. The loop gave a null row. */
	public class T_ForEachSparseArrays {
		public static function run():void {
			var a:Array = new Array();
			for (var i:int = 1; i <= 3; i++) {
				a[i] = [];
			}
			var n:int = 0;
			for each (var row:Array in a) {
				n++;
				trace(row == null, row.length, row[4]);
			}
			trace("rows", n, a.length);
		}
	}
}
