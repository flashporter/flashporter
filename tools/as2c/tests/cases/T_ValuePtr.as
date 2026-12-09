package
{
	// a value struct (Point) stored as a pointer must outlive the block that made it:
	// the holder's field is read after the function that set it returned
	public class VP_Holder
	{
		public var p:Point;
	}

	public class T_ValuePtr
	{
		private static function mk(x:Number, y:Number):Point
		{
			return new Point(x, y);
		}

		private static function setIt(h:VP_Holder):void
		{
			h.p = mk(3, 4);
		}

		private static function noise():void
		{
			var a:Array = [];
			for (var i:int = 0; i < 64; i++)
				a.push("noise" + i);
		}

		public static function run():void
		{
			var h:VP_Holder = new VP_Holder();
			setIt(h);
			noise(); // the stack of setIt is used again
			trace(h.p.x, h.p.y);
		}
	}
}
