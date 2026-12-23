package
{
	// o["name" + number]: fields, private ones, getters, dynamic properties, other numbers than whole ones, two classes at one place
	public class T_IndexJoined
	{
		public var list1:Array = [1, 2, 3];
		public var list2:Array = [4, 5, 6];
		public var size2:Number = 2.5;
		public var size3:int = -3;
		public var flag0:Boolean = true;
		public var name7:String = "seven";
		private var hidden1:String = "mine";
		public function get made1():String { return "made " + asked++; }
		private var asked:int = 0;
		private static var steps:int = 0;

		private static function step():int
		{
			steps++;
			return 2;
		}

		public static function run():void
		{
			var o:T_IndexJoined = new T_IndexJoined();
			var u:* = o;
			var sum:Number = 0;
			for (var turn:int = 0; turn < 3; turn++) {
				for (var i:Number = 1; i <= 2; i++) {
					for (var j:int = 0; j < 3; j++)
						sum += o["list" + i][j] * (turn + 1);
				}
				o.list2 = [turn, turn, turn];
			}
			trace(sum);
			trace(o["size" + 2], u["size" + 3], o["flag" + 0], o["name" + 7], o["hidden" + 1]);
			trace(o["made" + 1], u["made" + 1]);
			trace(o["list" + step()][0], steps);
			var d:Object = {a1: "one", "a1.5": "one and a half", "a-1": "minus", aNaN: "nan", a1000: "far"};
			var keys:Array = [1, 1.5, -1, NaN, 1000, 2];
			for (var k:int = 0; k < keys.length; k++) {
				var key:Number = keys[k];
				trace("a" + key, d["a" + key]);
			}
			var both:Array = [o, new T_IndexJoinedOther(), {size2: "plain"}, new T_IndexJoinedOther()];
			for (k = 0; k < both.length; k++)
				trace(both[k]["size" + 2]);
			var other:T_IndexJoinedOther = new T_IndexJoinedOther();
			other["extra" + 4] = "added";
			trace(other["extra" + 4], other["extra" + 5]);
			(function ():void {})();
			trace(("list" + 1) in o, o["list" + 1].length);
		}
	}
}

dynamic class T_IndexJoinedOther
{
	public var size2:String = "other";
}
