package
{
	import flash.display.Shape;
	import flash.display.Sprite;
	// width/height set on an object with scaleX/scaleY 0 did nothing (2026-12-16, Ruffle comparison RF-24): a
	// tween that shrinks to 0 and then sets the size left the object invisible. The size now comes from the
	// unscaled bounds. UNSURE: from Ruffle's behaviour, not checked in a Flash Player.
	public class T_SizeFromZeroScale
	{
		public static function run():void
		{
			var s:Sprite = new Sprite();
			s.graphics.beginFill(0);
			s.graphics.drawRect(5, 0, 10, 4);
			s.graphics.endFill();
			s.scaleX = 0;
			s.scaleY = 0;
			trace(s.width, s.height);
			s.width = 20;
			s.height = 2;
			trace(s.width, s.height, s.scaleX, s.scaleY);
			s.scaleX = 0.5;
			s.width = 30;
			trace(s.width, s.scaleX);
			var e:Shape = new Shape();
			e.scaleX = 0;
			e.width = 10;
			trace(e.width, e.scaleX);
			// A rotated shape's visual width no longer comes from scaleX alone.
			s.rotation = 90;
			s.scaleX = 0;
			s.width = 20;
			trace(s.scaleX);
			s.scaleY = 0;
			s.height = 20;
			trace(s.scaleY);
		}
	}
}
