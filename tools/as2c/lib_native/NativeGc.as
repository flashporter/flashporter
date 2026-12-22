// Declaration of the collector's test hook (as3/as3rt.c NativeGc_frameEnd): what the safe point between two
// frames does for the nursery (as3/as3gc.c), from a test's code. Without it a test never reaches a safe point,
// every block the runtime made stays FRESH and is scanned whole by each minor collection, and a missing note
// does not show.
package
{
	public class NativeGc
	{
		public static function frameEnd():void {}
		// an incremental collection begins (its marking goes on while the test's frames run), and is brought to its end
		public static function markBegin():void {}
		public static function markEnd():void {}
	}
}
