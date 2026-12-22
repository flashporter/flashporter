package
{
	import flash.display.Sprite;

	// 2026-12-22: `userData.x = 5` (an untyped object) on a Sprite whose class overrides x with its own getter and setter
	// wrote the engine's own field x (DisplayObject.x is one) and the class never saw it. Big Pixel Racing: the physics moved
	// the cars so, and the cars stood on the start line for the whole race, with the lap and the place never counted.
	public class T_DynAccessorOver
	{
		private static function move(o:*, n:Number):void
		{
			o.x = n;
			o.rotation = n * 2;
			o["y"] = n + 1;
			o.x += 1;
		}

		public static function run():void
		{
			var car:DynAccessorCar = new DynAccessorCar();
			var sub:DynAccessorCarSub = new DynAccessorCarSub();
			var plain:Sprite = new Sprite();
			for (var i:int = 0; i < 2; i++) { // (twice: a place of the program remembers what it found)
				for each (var o:* in [plain, car, sub, plain]) {
					move(o, 5 + i);
					trace(o.x, o["y"], o.rotation);
				}
			}
			trace(car.log);
			trace(sub.log);
			trace(car.x, car.y, plain.x, plain.y, plain.rotation);
			trace(car.hasOwnProperty("x"), "x" in car);
		}
	}
}
