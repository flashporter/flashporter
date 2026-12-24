package
{
	import flash.display.*;

	// 2026-12-24: Sprite.dropTarget was missing: the topmost object under the pointer that is not in the dragged sprite, kept after stopDrag.
	public class T_DropTarget
	{
		private static function box(name:String, x:Number):Sprite
		{
			var s:Sprite = new Sprite();
			s.name = name;
			s.graphics.beginFill(255);
			s.graphics.drawRect(0, 0, 40, 40);
			s.x = x;
			return s;
		}

		private static function named(o:DisplayObject):String
		{
			return o == null ? "null" : o.name;
		}

		public static function run():void
		{
			var st:Stage = new Stage(200, 100), a:Sprite = box("a", 0), b:Sprite = box("b", 100), d:Sprite = box("d", 0);
			trace(named(d.dropTarget));
			st.addChild(a);
			st.addChild(b);
			st.addChild(d);
			d.addChild(box("in d", 0));
			DisplayObject.pointerX = DisplayObject.pointerY = 10;
			d.startDrag();
			trace(named(d.dropTarget));
			DisplayObject.pointerX = 110;
			trace(named(d.dropTarget));
			d.stopDrag();
			DisplayObject.pointerX = 10;
			trace(named(d.dropTarget), named(a.dropTarget));
			DisplayObject.pointerX = 180;
			d.startDrag();
			trace(named(d.dropTarget));
			d.stopDrag();
		}
	}
}
