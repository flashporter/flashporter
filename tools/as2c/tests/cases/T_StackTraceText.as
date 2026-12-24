package {

	/** 2026-12-24: Error.getStackTrace was null, and a game that logs it with split or indexOf ended in #1009. OpenFL's
	 * test_getStackTraceStartsWithError has a text that starts with the error's name, and its CI runs it in Adobe AIR as well. */
	public class T_StackTraceText {
		public static function run():void {
			var e:Error = new Error("lost", 5);
			trace(e.getStackTrace().split("\n")[0]);
			try {
				throw new RangeError("far");
			} catch (r:RangeError) {
				trace(r.getStackTrace().indexOf("RangeError"));
			}
		}
	}
}
