package
{
	import flash.display.BitmapData;
	import flash.display.Graphics;
	import flash.display.Shape;
	import flash.display.Sprite;
	import flash.events.Event;
	import flash.geom.Point;

	public class UnpaintedBounds extends Sprite
	{
		public function UnpaintedBounds()
		{
			addEventListener(Event.ENTER_FRAME, measure);
		}

		private function measure(e:Event):void
		{
			removeEventListener(Event.ENTER_FRAME, measure);
			var row:Sprite = new Sprite();
			addChild(row);
			var content:Shape = new Shape();
			content.graphics.beginFill(0x246893);
			content.graphics.drawRect(6, 8, 24, 10);
			content.graphics.endFill();
			row.addChild(content);

			var g:Graphics = row.graphics;
			g.moveTo(-20, -20);
			trace("move", row.getBounds(row));
			g.drawRect(0, 0, 0, 22);
			trace("row", row.width, row.height, row.getRect(row), row.getBounds(row));

			var next:Shape = new Shape();
			next.graphics.beginFill(0x923412);
			next.graphics.drawRect(6, 8, 24, 10);
			next.y = row.height;
			addChild(next);

			var path:Shape = new Shape();
			addChild(path);
			g = path.graphics;
			g.drawRect(35, 3, 10, 8);
			var pt:Point = path.localToGlobal(new Point(40, 6));
			trace("hits", path.hitTestPoint(pt.x, pt.y), path.hitTestPoint(pt.x, pt.y, true));
			var target:Shape = new Shape();
			target.graphics.beginFill(0);
			target.graphics.drawRect(39, 5, 2, 2);
			addChild(target);
			trace("object", path.hitTestObject(target), target.hitTestPoint(pt.x, pt.y, true));
			removeChild(target);
			var pixels:BitmapData = new BitmapData(50, 20, true, 0);
			pixels.draw(path);
			trace("ink", pixels.getColorBoundsRect(0xff000000, 0, false));
			g.clear();
			g.drawRect(12, 4, 0, 0);
			trace("point", path.getBounds(path));
			g.clear();
			g.moveTo(5, 6);
			g.lineTo(15, 16);
			trace("line", path.getBounds(path));
			g.clear();
			g.curveTo(20, 60, 40, 0);
			trace("quadratic", path.getRect(path));
			g.clear();
			g.cubicCurveTo(0, 40, 40, 40, 40, 0);
			trace("cubic", path.getRect(path));

			var copy:Shape = new Shape();
			copy.graphics.copyFrom(g);
			g.drawRect(-10, -5, 0, 0);
			trace("copy", copy.getBounds(copy), path.getBounds(path));
			g.clear();
			trace("clear", path.getBounds(path), copy.getBounds(copy));
			g.beginFill(0);
			g.drawRect(10, 4, 5, 6);
			g.endFill();
			g.drawPath(Vector.<int>([2]), new Vector.<Number>());
			trace("short path", path.getBounds(path));
			g.drawPath(Vector.<int>([1, 2]), Vector.<Number>([NaN, 2, 4, 8]));
			g.drawRect(20, 10, 2, 2);
			trace("non-finite path", path.getBounds(path));
			g.clear();
			g.moveTo(NaN, 5);
			g.lineTo(Infinity, 8);
			trace("non-finite line", path.getBounds(path));
			g.clear();
			g.drawRect(5, 6, Infinity, 4);
			trace("non-finite rectangle", path.getBounds(path));
		}
	}
}
