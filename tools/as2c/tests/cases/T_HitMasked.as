package {
	import flash.display.Sprite;

	// hitTestPoint with shapeFlag: what a mask cuts away is not hit, and the mask itself is not hit either (Ruffle:
	// MovieClip hit_test_shape). Super Mario 63 asks the water of a level whether Mario is in it; the pattern of its cave water
	// is larger than the water that masks it, so he swam in the air above (a play of 2026-12-22)
	public class T_HitMasked {
		private static function box(x:Number, y:Number, w:Number, h:Number):Sprite
		{
			var s:Sprite = new Sprite();
			s.graphics.beginFill(0x0000FF);
			s.graphics.drawRect(x, y, w, h);
			s.graphics.endFill();
			return s;
		}

		private static function show(what:String, s:Sprite, y:Array):void
		{
			var out:Array = [];
			for (var i:int = 0; i < y.length; i++)
				out.push(s.hitTestPoint(50, y[i], true));
			trace(what, out.join(" "));
		}

		public static function run():void
		{
			var places:Array = [10, 60, 110, 160]; // above all, in the pattern alone, in both, in the water alone
			var level:Sprite = new Sprite();
			var pattern:Sprite = box(0, 50, 100, 100);
			var water:Sprite = box(0, 100, 100, 100);
			level.addChild(water);
			level.addChild(pattern);
			show("no mask", level, places);
			pattern.mask = water;
			show("masked", level, places);
			show("the pattern asked itself", pattern, places);
			show("the mask asked itself", water, places);
			level.x = 30; level.y = 20; level.scaleX = 2;
			show("moved", level, [30, 80, 130, 180]);
			level.x = 0; level.y = 0; level.scaleX = 1;
			var other:Sprite = new Sprite(); // the mask lies in another clip, which is moved
			other.y = 40;
			other.addChild(water);
			show("mask elsewhere", level, [110, 130, 145]);
			var outer:Sprite = new Sprite();
			outer.addChild(level);
			show("one level deeper", outer, [110, 130, 145]);
			pattern.mask = null;
			show("mask gone", outer, places);
		}
	}
}
