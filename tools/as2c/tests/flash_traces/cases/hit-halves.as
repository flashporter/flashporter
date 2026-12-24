// Where hitTestPoint finds the sides of a square at 100 to 120, a hundredth
// of a pixel at a time: 1 for a hit. The point is cut to whole twips, then,
// for the shape, taken to a pixel, a half to the even one.
package
{
	import flash.display.Sprite;
	import flash.events.Event;

	public class HitHalves extends Sprite
	{
		private var square:Sprite = new Sprite();
		private var frames:int = 0;

		public function HitHalves()
		{
			square.graphics.beginFill(0xff0000);
			square.graphics.drawRect(0, 0, 20, 20);
			square.graphics.endFill();
			square.x = square.y = 100;
			addChild(square);
			addEventListener(Event.ENTER_FRAME, frame);
		}

		private function side(from:int, across:Boolean, shape:Boolean):String
		{
			var hits:String = "";
			for (var i:int = 0; i < 30; i++)
			{
				var at:Number = (from + i) / 100;
				hits += (across ? square.hitTestPoint(at, 110, shape) : square.hitTestPoint(110, at, shape)) ? "1" : "0";
			}

			return hits;
		}

		private function frame(event:Event):void
		{
			if (++frames != 2)
			{
				return;
			}

			for each (var from:int in [9940, 9990, 10040, 11940, 11990, 12040])
			{
				trace(from, side(from, true, true), side(from, false, true), side(from, true, false), side(from, false, false));
			}
		}
	}
}
