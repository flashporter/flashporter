// Declarations only (tools/as2c/lib_native): the platform's on-screen keyboard, for TextField input
// (as3/as3rt.c NativeKeyboard_open; the 3DS shows its software keyboard, a test can answer instead
// through SoftKeyboard.answer). Returns the text, or null when it was cancelled.
package
{
	public class NativeKeyboard
	{
		public static function open(initial:String, maxChars:int, restrict:String):String { return null; }
	}
}
