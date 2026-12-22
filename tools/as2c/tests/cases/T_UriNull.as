package
{
	// 2026-12-19: the URI functions' String parameter is coerced like every String parameter (undefined and null
	// become null), and the native functions read a null String as "null" (avmplus Toplevel.cpp: if (!in) in =
	// core->knull); a call with no argument gets the declared default "undefined". Hack Slash Crawl's
	// MochiServices.urlOptions calls unescape(parts[1]) on a "&" piece without "=" and was TypeError #1009.
	public class T_UriNull
	{
		public static function run():void
		{
			trace(unescape(undefined), unescape(null), unescape());
			trace(escape(undefined), escape(null), escape());
			trace(encodeURIComponent(undefined), encodeURIComponent(null), encodeURIComponent());
			trace(encodeURI(undefined), encodeURI(null), encodeURI());
			trace(decodeURIComponent(undefined), decodeURIComponent(null), decodeURIComponent());
			trace(decodeURI(undefined), decodeURI(null), decodeURI());
			var pieces:Array = "undefined".split("=");
			var o:Object = {};
			o[unescape(pieces[0])] = unescape(pieces[1]);
			trace(pieces.length, o["undefined"], o[undefined]);
		}
	}
}
