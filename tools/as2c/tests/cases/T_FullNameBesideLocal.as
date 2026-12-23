package
{
	import flash.display.Sprite;
	import flash.geom.Point;
	import flash.utils.Dictionary;

	// A class written with its package is that class, also where a variable, a parameter or a field has its short name (a
	// scrambled SWF's names: Battle Panic's `var _7__:BitmapData;` and `new $20$21._7__(...)`)
	public class T_FullNameBesideLocal
	{
		private var Dictionary:int = 7;

		public static function run():void
		{
			(new T_FullNameBesideLocal()).check(3);
		}

		private function check(Point:int):void
		{
			var Sprite:String = "text";
			var s:flash.display.Sprite = new flash.display.Sprite();
			s.x = Point;
			var p:Object = new flash.geom.Point(4, 5);
			var d:Object = new flash.utils.Dictionary();
			d["a"] = this.Dictionary + 1;
			trace(s.x, Sprite, p.y, flash.geom.Point.distance(new flash.geom.Point(0, 0), new flash.geom.Point(3, 4)));
			trace(d["a"], Dictionary, s is flash.display.Sprite, Point);
			// in the values of an object (Decision 2: `{objClass: units.EntityScrap, frames: 9}`)
			var o:Object = {objClass: flash.geom.Point, list: [flash.geom.Point], frames: 9};
			trace(new o.objClass(6, 8).length, o.list[0] == o.objClass, o.frames);
		}
	}
}
