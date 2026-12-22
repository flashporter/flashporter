package
{
	// 2026-12-19: a call that leaves out a required parameter. Flash evaluates the arguments it is given and
	// throws ArgumentError #1063 without entering the function (avmplus MethodEnv::argcError). It was an
	// AS2C_TODO ("missing argument") and stopped the translation (Hack Slash Crawl's SwfSymbols: new hud()).
	public class T_ArgCount
	{
		internal static var log:String = "";

		private static function arg():int
		{
			log += "arg ";
			return 7;
		}

		public static function need2(a:int, b:String):String
		{
			log += "entered ";
			return a + b;
		}

		public static function need1(x:int):String
		{
			log += "entered ";
			return String(x);
		}

		public static function run():void
		{
			try {
				need2();
				trace("no error");
			} catch (e:ArgumentError) {
				trace("need2()", e.errorID, e is ArgumentError);
			}
			try {
				need2(arg());
				trace("no error");
			} catch (e2:ArgumentError) {
				trace("need2(arg())", e2.errorID);
			}
			trace("log [" + log + "]");
			try {
				need2(1);
				trace("no error");
			} catch (e3:ArgumentError) {
				trace("need2(1)", e3.errorID);
			}
			trace("log [" + log + "]");
			var p:Pair = null;
			try {
				p = new Pair(5);
				trace("no error");
			} catch (e4:ArgumentError) {
				trace("new Pair(5)", e4.errorID);
			}
			trace(p == null, "log [" + log + "]");
		}
	}
}

class Pair
{
	public function Pair(a:int, b:int)
	{
		T_ArgCount.log += "Pair " + a + "," + b + " ";
	}
}
