package {
	import flash.display.DisplayObject;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.geom.ColorTransform;
	import flash.geom.Matrix;
	import flash.geom.Point;

	// Null, the stage and a wrong index given to a display object. transform.matrix = null and transform.colorTransform = null
	// read through the null and crashed (2026-12-24). The lines up to "stop listening with null" are those of swf2es's
	// tests/player/scripts/RefusedArguments.as (bebcb2eb0, Apache-2.0), with the output its reference recorded in Adobe AIR.
	public class T_NullArguments {
		private static function of(what:String, f:Function):void {
			try {
				trace(what + ":", f());
			} catch (e:Error) {
				trace(what + ":", e.name, e.errorID);
			}
		}

		public static function run():void {
			var o:Sprite = new Sprite(), kid:Sprite = new Sprite(), stage:Stage = new Stage(200, 100);
			o.addChild(kid);
			of("add itself", function():* { return o.addChild(o); });
			of("add its parent", function():* { return kid.addChild(o); });
			of("add the stage", function():* { return o.addChild(stage); });
			of("add the stage past the end", function():* { return o.addChildAt(stage, 9); });
			of("add the stage to itself", function():* { return stage.addChild(stage); });
			of("add null past the end", function():* { return o.addChildAt(null, 9); });
			of("contains null", function():* { return o.contains(null); });
			of("contains itself", function():* { return o.contains(o); });
			of("index of another", function():* { o.setChildIndex(new Sprite(), 0); return "ok"; });
			of("index past the end of another", function():* { o.setChildIndex(new Sprite(), 1); return "ok"; });
			of("index of null past the end", function():* { o.setChildIndex(null, 9); return "ok"; });
			of("transform null", function():* { o.transform = null; return "ok"; });
			of("colorTransform null", function():* { o.transform.colorTransform = null; return "ok"; });
			of("matrix null", function():* { o.transform.matrix = null; return "ok"; });
			of("hitTestObject null", function():* { return o.hitTestObject(null); });
			of("globalToLocal null", function():* { return o.globalToLocal(null); });
			of("localToGlobal null", function():* { return o.localToGlobal(null); });
			of("listen with null", function():* { o.addEventListener("x", null); return "ok"; });
			of("stop listening with null", function():* { o.removeEventListener("x", null); return "ok"; });

			// what a refused value leaves as it was
			var s:Shape = new Shape();
			s.x = 30;
			s.scaleX = 2;
			s.alpha = 0.5;
			try {
				s.transform.colorTransform = null;
			} catch (e:TypeError) {
			}
			s.transform.matrix = null;
			trace(s.x, s.scaleX, s.alpha, o.numChildren, o.getChildAt(0) == kid);
			s.transform.matrix = new Matrix(1, 0, 0, 1, 5, 6);
			s.transform.colorTransform = new ColorTransform(1, 1, 1, 0.25);
			trace(s.x, s.y, s.scaleX, s.alpha, s.globalToLocal(new Point(6, 8)));
		}
	}
}
