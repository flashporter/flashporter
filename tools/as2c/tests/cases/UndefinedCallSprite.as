// the display class of T_UndefinedCall: Naya's Quest's Main extends Sprite
package {
	import flash.display.Sprite;

	public class UndefinedCallSprite extends Sprite {
		public function start(reach:Boolean):void {
			if (reach)
				init();
			trace("sprite past the call, reach = " + reach);
		}
	}
}
