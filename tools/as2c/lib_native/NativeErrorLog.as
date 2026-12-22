// Declaration of the engine's log of uncaught errors (as3/as3rt.c NativeErrorLog_uncaught): Flash Player
// (the release player a game runs in) shows nothing and goes on; the engine writes one line to stderr.
package
{
	public class NativeErrorLog
	{
		public static function uncaught(error:*):void {}
	}
}
