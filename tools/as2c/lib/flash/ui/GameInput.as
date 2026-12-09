// flash.ui.GameInput: the console has no game input device of this API (a 3DS pad is read as keys,
// flash.ui.Keyboard); as on a desktop without one, isSupported is false and there are no devices.
package flash.ui
{
	public final class GameInput
	{
		public static const isSupported:Boolean = false;

		public static function get numDevices():int
		{
			return 0;
		}
	}
}
