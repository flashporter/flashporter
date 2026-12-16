package
{
	import flash.display.DisplayObject;
	import flash.display.Sprite;
	import flash.display.Stage;
	import flash.geom.Rectangle;

	// A game that sets the dragged sprite's x / y itself (snapping to a grid) keeps that change: the drag goes on from
	// there, as in Ruffle, which moves the sprite by the pointer's change. The next frame put the sprite back.
	public class T_DragMoved
	{
		public static function run():void
		{
			var stage:Stage = new Stage(400, 240);
			var s:Sprite = new Sprite();
			s.x = 10;
			s.y = 20;
			stage.addChild(s);
			DisplayObject.pointerX = 15;
			DisplayObject.pointerY = 25;
			s.startDrag();
			DisplayObject.pointerX = 22;
			stage.enterFrame();
			trace(s.x, s.y);
			s.x = 32;
			stage.enterFrame();
			trace(s.x, s.y);
			DisplayObject.pointerX = 25;
			DisplayObject.pointerY = 30;
			stage.enterFrame();
			trace(s.x, s.y);
			s.stopDrag();
			// the bounds do not count as a change by the game: the sprite comes back with the pointer
			s.x = 0;
			s.y = 0;
			DisplayObject.pointerX = 0;
			DisplayObject.pointerY = 0;
			s.startDrag(false, new Rectangle(0, 0, 50, 50));
			DisplayObject.pointerX = 80;
			stage.enterFrame();
			trace(s.x, s.y);
			DisplayObject.pointerX = 40;
			stage.enterFrame();
			trace(s.x, s.y);
			s.stopDrag();
		}
	}
}
