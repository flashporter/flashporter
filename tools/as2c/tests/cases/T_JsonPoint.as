package
{
	import flash.geom.Point;
	import flash.geom.Rectangle;

	// JSON.stringify of a Point or a Rectangle: its variables, then its getters. They came out as {}, so a save that
	// keeps a position lost it. (A Rectangle's getters: playerglobal's order, not checked in Flash Player)
	public class T_JsonPoint
	{
		public static function run():void
		{
			trace(JSON.stringify(new Point(3, 4)));
			trace(JSON.stringify({at: new Point(0, 2), n: 1}));
			trace(JSON.stringify([new Point(1, 0)]));
			var back:Object = JSON.parse(JSON.stringify(new Rectangle(1, 2, 30, 40)));
			trace(back.x, back.y, back.width, back.height, back.right, back.bottom, back.topLeft.x, back.size.y);
		}
	}
}
