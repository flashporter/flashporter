package {
	import flash.display.Loader;
	import flash.net.URLRequest;
	import flash.text.Font;

	/** 2026-12-24: what these hold before anything is set. The nulls are OpenFL's FontTest, URLRequestTest and LoaderInfoTest
	 * (MIT), which its CI runs in Adobe AIR as well. */
	public class T_NothingSetYet {
		public static function run():void {
			var f:Font = new Font();
			trace(f.fontStyle, f.fontType);
			f = new NothingSetYetFont();
			trace(f.fontStyle, f.fontType); // (a font of the program's)
			var r:URLRequest = new URLRequest("a");
			trace(r.contentType, r.method);
			var l:Loader = new Loader();
			trace(l.contentLoaderInfo.url, l.contentLoaderInfo.contentType);
			l.load(new URLRequest("nothing.png"));
			trace(l.contentLoaderInfo.url, l.contentLoaderInfo.contentType != null);
			l.close();
		}
	}
}
