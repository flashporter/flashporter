package
{
	import flash.display.Bitmap;
	import flash.display.BitmapData;
	import flash.display.DisplayObject;
	import flash.display.Shape;
	import flash.display.SimpleButton;
	import flash.display.Sprite;
	import flash.geom.Rectangle;
	import flash.text.TextField;

	// 2026-12-23, Alter: a container keeps the corners of its content (DisplayObjectContainer.outline) instead of asking every leaf
	// at each getBounds, width and hitTestObject. Two trees get the same changes: one is asked after every change (it keeps its
	// outlines), the other one is new each time (it never kept any). Both answers must be the same.
	public class T_Outline
	{
		private static var changes:Array = [];
		private static var wrong:int = 0;

		private static function box(x:Number, y:Number, w:Number, h:Number):Shape
		{
			var s:Shape = new Shape();
			s.graphics.beginFill(0xff0000);
			s.graphics.drawRect(x, y, w, h);
			s.graphics.endFill();
			return s;
		}

		private static function tree():Object
		{
			var o:Object = {};
			o.top = new Sprite();
			o.mid = new Sprite();
			o.low = new Sprite();
			o.other = new Sprite();
			o.shape = box(0, 0, 10, 10);
			o.top.addChild(o.mid);
			o.top.addChild(o.other);
			o.mid.addChild(o.low);
			o.low.addChild(o.shape);
			o.other.addChild(box(100, 0, 5, 5));
			return o;
		}

		private static function round(r:Rectangle):String
		{
			return [r.x, r.y, r.width, r.height].map(function(v:Number, i:int, a:Array):Number { return Math.round(v * 100) / 100; }).join(" ");
		}

		private static function look(o:Object):String
		{
			return round(o.top.getBounds(o.top)) + " | " + round(o.mid.getBounds(o.top)) + " | " + round(o.low.getBounds(o.other)) + " | " +
				Math.round(o.top.width * 100) / 100;
		}

		private static var kept:Object;
		private static function change(what:String, f:Function):void
		{
			changes.push(f);
			f(kept);
			var fresh:Object = tree();
			for each (var g:Function in changes)
				g(fresh);
			var a:String = look(kept), b:String = look(fresh);
			trace(what + ":", a);
			if (a != b) {
				wrong++;
				trace("  measured:", b);
			}
		}

		public static function run():void
		{
			kept = tree();
			look(kept);
			change("a leaf moves", function(o:Object):void { o.shape.x = 20; });
			change("the middle turns", function(o:Object):void { o.mid.rotation = 90; });
			change("the lowest is scaled", function(o:Object):void { o.low.scaleX = 2; o.low.scaleY = 3; });
			change("drawn again", function(o:Object):void { o.shape.graphics.beginFill(0); o.shape.graphics.drawRect(-50, 0, 10, 10); });
			change("drawn over", function(o:Object):void { o.shape.graphics.clear(); o.shape.graphics.beginFill(0); o.shape.graphics.drawCircle(0, 0, 8); });
			change("a container draws", function(o:Object):void { o.low.graphics.beginFill(0); o.low.graphics.drawRect(0, 0, 3, 60); });
			change("a child more", function(o:Object):void { o.extra = box(0, -40, 4, 4); o.low.addChild(o.extra); });
			change("it goes elsewhere", function(o:Object):void { o.other.addChild(o.extra); });
			change("its new parent moves", function(o:Object):void { o.other.x = -30; });
			change("it is gone", function(o:Object):void { o.other.removeChild(o.extra); });
			change("moved outside, then back", function(o:Object):void { o.extra.x = 300; o.low.addChild(o.extra); });
			change("a Bitmap", function(o:Object):void { o.picture = new Bitmap(new BitmapData(30, 20, false, 0)); o.other.addChild(o.picture); });
			change("another picture", function(o:Object):void { o.picture.bitmapData = new BitmapData(200, 10, false, 0); });
			change("no picture", function(o:Object):void { o.picture.bitmapData = null; });
			change("a TextField", function(o:Object):void { o.text = new TextField(); o.text.width = 70; o.text.height = 25; o.other.addChild(o.text); });
			change("wider", function(o:Object):void { o.text.width = 400; });
			change("a button", function(o:Object):void {
				o.up = box(0, 0, 40, 40);
				o.button = new SimpleButton(o.up, o.up, o.up, o.up);
				o.button.y = 200;
				o.mid.addChild(o.button);
			});
			change("in its state", function(o:Object):void { o.up.x = 77; });
			change("another state", function(o:Object):void { o.button.upState = box(0, 0, 90, 90); });
			change("a leaf by name", function(o:Object):void { o.shape["y"] = -333; });
			change("width set", function(o:Object):void { o.low.width = 55; });
			change("many children", function(o:Object):void {
				o.many = new Sprite();
				for (var i:int = 0; i < 60; i++) {
					var b:Shape = box(-2, -2, 4, 4);
					b.x = (i * 37) % 101;
					b.y = (i * 53) % 89;
					b.rotation = i * 7;
					o.many.addChild(b);
				}
				o.low.addChild(o.many);
			});
			change("they turn", function(o:Object):void { o.many.rotation = 31; });
			change("one of many moves", function(o:Object):void { o.many.getChildAt(7).x = 500; });
			change("again", function(o:Object):void { o.many.getChildAt(7).x = 40; });
			change("another too", function(o:Object):void { o.many.getChildAt(7).y = -90; o.many.getChildAt(20).y = 700; });
			change("only the other", function(o:Object):void { o.many.getChildAt(20).y = 5; });
			change("it draws", function(o:Object):void { o.many.getChildAt(20).graphics.drawRect(0, 0, 1, 900); });
			change("the first goes", function(o:Object):void { o.many.removeChildAt(7); });
			change("a new one comes", function(o:Object):void { o.many.addChildAt(box(-600, 0, 3, 3), 3); });
			change("the new one moves", function(o:Object):void { o.many.getChildAt(3).x = 100; });
			change("many of many move", function(o:Object):void { for (var i:int = 0; i < 50; i++) o.many.getChildAt(i).x += i * 9; });
			change("one goes elsewhere", function(o:Object):void { o.other.addChild(o.many.getChildAt(49)); });
			change("the container draws", function(o:Object):void { o.many.graphics.beginFill(0); o.many.graphics.drawRect(-900, -900, 5, 5); });
			change("the whole turns", function(o:Object):void { o.top.rotation = 45; });
			change("all children gone", function(o:Object):void { while (o.low.numChildren > 0) o.low.removeChildAt(0); });
			trace("different:", wrong);
		}
	}
}
