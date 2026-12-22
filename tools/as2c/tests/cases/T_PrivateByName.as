package
{
	// Members by name as Flash finds them (as3rt.h dyn_get_in): a private member only from the code of
	// its own class, hasOwnProperty / `in` only public members. Anodyne: FlxSprite.destroy's
	// `if (hasOwnProperty("parent")) this["parent"] = null;` nulled Checkpoint's private parent, and
	// Checkpoint.destroy then read parent.autosave_icon (TypeError, a room change stopped half done).
	public class T_PrivateByName
	{
		public static function run():void
		{
			var c:PB_Child = new PB_Child();
			c.check();
			trace(c.readByName("open"));
			// a name that only the engine's own MovieClip uses, for itself: a property like any other (Every Day the Same
			// Dream's `carsBeforeYou.moving = true` was translated as an assignment to that method)
			var clip:flash.display.MovieClip = new flash.display.MovieClip();
			clip.moving = true;
			trace(clip.moving, clip.hasOwnProperty("moving"));
		}
	}
}
