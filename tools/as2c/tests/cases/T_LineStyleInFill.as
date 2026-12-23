package
{
	import flash.display.BitmapData;
	import flash.display.Shape;

	// 2026-12-23: a line style set in the middle of a filled path changes the line from there on; the fill goes on with all the points up
	// to endFill (Flash, Ruffle's Drawing: the fill path and the line path are two). Here the fill was cut in two at each lineStyle, each
	// part closed by itself: Shopping Cart Hero 3's ground, whose surface alone has a line, was a strip in the sky.
	public class T_LineStyleInFill
	{
		private static function look(name:String, s:Shape, places:Array):void
		{
			var bd:BitmapData = new BitmapData(100, 100, false, 0x000000);
			bd.draw(s);
			var out:Array = [];
			for (var i:int = 0; i < places.length; i += 2)
				out.push(bd.getPixel(places[i], places[i + 1]).toString(16));
			trace(name + ": " + out.join(" "));
		}

		public static function run():void
		{
			// the ground: up the left side, along the surface with a line, down the right side without one
			var s:Shape = new Shape();
			s.graphics.beginFill(0x00FF00);
			s.graphics.moveTo(10, 90);
			s.graphics.lineTo(10, 50);
			s.graphics.lineStyle(4, 0xFF0000);
			s.graphics.lineTo(50, 40);
			s.graphics.lineTo(90, 50);
			s.graphics.lineStyle();
			s.graphics.lineTo(90, 90);
			s.graphics.endFill();
			look("ground", s, [15, 85, 50, 60, 85, 85, 50, 40, 50, 20, 10, 70, 5, 95]);
			trace(s.width, s.height);

			// two colours of line, and a second fill after it
			s = new Shape();
			s.graphics.lineStyle(4, 0xFF0000);
			s.graphics.beginFill(0x00FF00);
			s.graphics.moveTo(10, 10);
			s.graphics.lineTo(60, 10);
			s.graphics.lineStyle(4, 0x0000FF);
			s.graphics.lineTo(60, 60);
			s.graphics.lineTo(10, 60);
			s.graphics.lineStyle(4, 0xFFFFFF);
			s.graphics.lineTo(10, 10);
			s.graphics.endFill();
			s.graphics.lineStyle();
			s.graphics.beginFill(0xFFFF00);
			s.graphics.drawRect(70, 70, 20, 20);
			s.graphics.endFill();
			look("square", s, [35, 10, 60, 35, 35, 60, 10, 35, 35, 35, 20, 50, 50, 20, 80, 80, 65, 80]);

			// a hole drawn after the change of style belongs to the same fill
			s = new Shape();
			s.graphics.beginFill(0x00FF00);
			s.graphics.drawRect(10, 10, 80, 80);
			s.graphics.lineStyle(2, 0xFF0000);
			s.graphics.drawRect(30, 30, 40, 40);
			s.graphics.endFill();
			look("hole", s, [20, 20, 50, 50, 30, 50, 10, 50, 80, 80]);
			trace(s.hitTestPoint(20, 20, true), s.hitTestPoint(50, 50, true));

			// lines alone: each its own style
			s = new Shape();
			s.graphics.lineStyle(4, 0xFF0000);
			s.graphics.moveTo(10, 20);
			s.graphics.lineTo(50, 20);
			s.graphics.lineStyle(4, 0x0000FF);
			s.graphics.lineTo(90, 20);
			look("lines", s, [30, 20, 70, 20, 50, 60]);
		}
	}
}
