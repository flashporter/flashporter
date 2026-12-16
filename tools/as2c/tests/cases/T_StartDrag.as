package
{
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.geom.Rectangle;

	// Sprite.startDrag / stopDrag (audit RUFFLE_COMPARISON_2026-11-27 RF-27): the sprite follows the pointer,
	// keeping where it was taken (or its x/y at the pointer with lockCenter), inside the bounds, until stopDrag.
	// Both were empty: the sprite never moved.
	public class T_StartDrag
	{
		public static function run():void
		{
			var stage:Stage = new Stage(400, 240);
			var box:Sprite = new Sprite();
			box.x = 50;
			stage.addChild(box);
			var s:Sprite = new Sprite();
			s.x = 10;
			s.y = 20;
			box.addChild(s);
			flash.display.DisplayObject.pointerX = 65;
			flash.display.DisplayObject.pointerY = 25;
			s.startDrag();
			trace(s.x, s.y);
			flash.display.DisplayObject.pointerX = 100;
			flash.display.DisplayObject.pointerY = 40;
			stage.enterFrame();
			trace(s.x, s.y);
			s.stopDrag();
			flash.display.DisplayObject.pointerX = 200;
			stage.enterFrame();
			trace(s.x, s.y);
			s.startDrag(true, new Rectangle(0, 0, 100, 30));
			trace(s.x, s.y);
			flash.display.DisplayObject.pointerX = 20;
			flash.display.DisplayObject.pointerY = -50;
			stage.enterFrame();
			trace(s.x, s.y);
			box.stopDrag();
			flash.display.DisplayObject.pointerX = 90;
			stage.enterFrame();
			trace(s.x, s.y);
		}
	}
}
