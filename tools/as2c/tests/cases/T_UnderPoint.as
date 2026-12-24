package
{
	import flash.display.DisplayObject;
	import flash.display.DisplayObjectContainer;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.geom.Point;

	// 2026-12-24, Battle Panic: getObjectsUnderPoint asks nothing inside an object whose box the point is not in, and gives what the
	// plain walk over every object gives: turned, scaled, hidden and empty ones too, the parent before what is in it.
	public class T_UnderPoint
	{
		private static function plain(o:DisplayObjectContainer, p:Point, out:Array):Array
		{
			for (var i:int = 0; i < o.numChildren; i++) {
				var c:DisplayObject = o.getChildAt(i);
				if (c.hitTestPoint(p.x, p.y))
					out.push(c);
				if (c is DisplayObjectContainer)
					plain(c as DisplayObjectContainer, p, out);
			}
			return out;
		}

		private static function names(a:Array):String
		{
			var s:String = "";
			for each (var o:DisplayObject in a)
				s += o.name + " ";
			return s;
		}

		private static function box(name:String, x:Number, y:Number, w:Number, h:Number):Shape
		{
			var s:Shape = new Shape();
			s.graphics.beginFill(0xff0000);
			s.graphics.drawRect(0, 0, w, h);
			s.graphics.endFill();
			s.x = x;
			s.y = y;
			s.name = name;
			return s;
		}

		public static function run():void
		{
			var top:Sprite = new Sprite();
			top.x = 5;
			for (var g:int = 0; g < 12; g++) {
				var group:Sprite = new Sprite();
				group.name = "g" + g;
				group.x = 40 + (g % 4) * 60;
				group.y = 40 + int(g / 4) * 60;
				group.rotation = g * 31;
				group.scaleX = 1 + g * 0.1;
				for (var k:int = 0; k < 5; k++)
					group.addChild(box("g" + g + "b" + k, k * 9 - 20, k * 7 - 15, 14, 18));
				if (g == 5)
					group.visible = false;
				var inner:Sprite = new Sprite();
				inner.name = "g" + g + "in";
				inner.scaleY = -0.5;
				if (g != 7)
					inner.addChild(box("g" + g + "deep", -30, 3, 60, 10));
				group.addChild(inner);
				top.addChild(group);
			}
			var asked:int = 0, wrong:int = 0, found:int = 0;
			for (var y:int = 0; y < 220; y += 7) {
				for (var x:int = 0; x < 300; x += 7) {
					var p:Point = new Point(x, y);
					var a:Array = top.getObjectsUnderPoint(p), b:Array = plain(top, p, []);
					asked++;
					found += a.length;
					if (names(a) != names(b)) {
						if (wrong++ < 3)
							trace("at", x, y, names(a), "not", names(b));
					}
				}
			}
			trace(asked, wrong, found > 500);
			trace(names(top.getObjectsUnderPoint(new Point(45, 40))));
			trace((top.getChildAt(5) as Sprite).getObjectsUnderPoint(new Point(105, 100)).length > 0);
			trace(top.getObjectsUnderPoint(new Point(NaN, 3)).length, top.getObjectsUnderPoint(new Point(9999, 3)).length);
			// far away: not one of the leaves is asked for its box
			var many:Sprite = new Sprite();
			for (var m:int = 0; m < 50; m++) {
				var one:Sprite = new Sprite();
				one.x = m * 20;
				for (var n:int = 0; n < 4; n++)
					one.addChild(new UnderPointLeaf());
				many.addChild(one);
			}
			many.getObjectsUnderPoint(new Point(5, 5)); // (the outlines are made)
			UnderPointLeaf.asked = 0;
			trace(many.getObjectsUnderPoint(new Point(5, 5)).length, UnderPointLeaf.asked);
		}
	}
}
