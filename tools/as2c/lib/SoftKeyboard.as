// The on-screen keyboard of the console, asked for by an editable TextField (not a Flash class):
// the platform's keyboard when there is one, or an answer a test gives. On the 3DS it is the
// system's software keyboard (swkbd, platform/flash/main_3ds.c); the PC runner has none.
package
{
	public class SoftKeyboard
	{
		// tests: what the keyboard would return (a function of initial, maxChars, restrict)
		public static var answer:Function;

		public static function ask(initial:String, maxChars:int, restrict:String):String
		{
			if (answer != null)
				return answer(initial, maxChars, restrict);
			return NativeKeyboard.open(initial, maxChars, restrict);
		}
	}
}
