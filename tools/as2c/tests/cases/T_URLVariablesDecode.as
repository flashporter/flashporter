// flash.net.URLVariables.decode (2026-12-23): a "%" that is no code threw URIError; an empty text, or a "&" at the end, passed
// where Flash Player throws Error #2101.
package {
	import flash.net.URLVariables;

	public class T_URLVariablesDecode {
		private static function read(text:String):void {
			try {
				var v:URLVariables = new URLVariables(text);
				trace(v.a, "|", v.b);
			} catch (e:Error) {
				trace("error", e.errorID);
			}
		}

		public static function run():void {
			read("a=100%&b=%zz%41");
			read("a=1+1&b=%C3%BC%2B");
			read("a=1&a=2&b=");
			read("a=x=y&b=%25");
			read("a=%FC&b=1");
			read("");
			read("a=1&");
			read("a=1&&b=2");
			read("a=1&b");
			read(null);
		}
	}
}
