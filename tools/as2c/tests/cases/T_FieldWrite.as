package
{
	// a class with value-struct fields (C: Point and Rectangle stored in place)
	public class FW_Holder
	{
		public var p:Point;
		public var r:Rectangle;
	}

	public class T_FieldWrite
	{
		public static function run():void
		{
			var h:FW_Holder = new FW_Holder();
			var name:String = "p";
			h[name] = new Point(1, 2);
			trace(h.p.x, h.p.y);
			name = "r";
			try
			{
				h[name] = new Point(3, 4);
				trace("no error");
			}
			catch (e:Error)
			{
				trace("point in rect", e.errorID);
			}
			name = "p";
			try
			{
				h[name] = new Rectangle(0, 0, 5, 6);
				trace("no error");
			}
			catch (e:Error)
			{
				trace("rect in point", e.errorID);
			}
		}
	}
}
