package
{
	// Writing length, unshift and splice on a null Array or Vector (audit CODE_REVIEW_AS3_2026-12-08 M3): Flash
	// throws TypeError #1009, which the game can catch. List_setLength read the null list and crashed.
	public class T_NullListLength
	{
		public static function run():void
		{
			var a:Array = null;
			try {
				a.length = 0;
				trace("length set");
			} catch (e:TypeError) {
				trace("length", e.errorID);
			}
			try {
				a.unshift(1);
				trace("unshift done");
			} catch (e2:TypeError) {
				trace("unshift", e2.errorID);
			}
			try {
				a.splice(0, 1);
				trace("splice done");
			} catch (e3:TypeError) {
				trace("splice", e3.errorID);
			}
			var v:Vector.<int> = null;
			try {
				v.length = 3;
				trace("vector length set");
			} catch (e4:TypeError) {
				trace("vector length", e4.errorID);
			}
			a = [1, 2];
			a.length = 1;
			trace(a.length, a);
		}
	}
}
