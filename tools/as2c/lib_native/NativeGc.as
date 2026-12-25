// Declarations of the collector's hooks: how much memory there is in use (flash.system.System), and for the tests (as3/as3rt.c NativeGc_frameEnd): what the safe point between two
// frames does for the nursery (as3/as3gc.c), from a test's code. Without it a test never reaches a safe point,
// every block the runtime made stays FRESH and is scanned whole by each minor collection, and a missing note
// does not show.
package
{
	public class NativeGc
	{
		// bytes: what lived at the last collection and what was made since; what was taken from the machine
		public static function memoryUsed():Number { return 0; }
		public static function memoryTaken():Number { return 0; }
		public static function frameEnd():void {}
		// an incremental collection begins (its marking goes on while the test's frames run), and is brought to its end
		public static function markBegin():void {}
		public static function markEnd():void {}
		// a program's object asked for a collection that has not begun (NativeWeak.ask)
		public static function asked():Boolean { return false; }
		// the safe point's part of NativeWeak.globalAside
		public static function globalsAside():void {}
	}
}
