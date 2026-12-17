// new Function() is a function that does nothing; new Function("body") is EvalError #1066 in Flash Player.
// String(f) of any function is "function Function() {}" (Ruffle's avm2/function_proto test).
package
{
	public class T_NewFunction
	{
		private static var count:int = 0;

		private static function bump():String
		{
			count++;
			return "x";
		}

		public static function run():void
		{
			var f:Function = new Function();
			trace("call " + f(1, "a"));
			trace("type " + (typeof f) + " " + (f is Function));
			trace("text " + f);
			trace("length " + f.length);
			var g:* = new Function;
			trace("untyped " + g());
			try {
				new Function(bump());
				trace("no error");
			} catch (e:Error) {
				trace("body " + e.errorID + " count " + count);
			}
			trace("named " + String(run));
		}
	}
}
