package
{
	import flash.display.LoaderInfo;
	import flash.net.LocalConnection;
	import flash.net.URLLoader;
	import flash.system.Security;

	// 2026-12-22, Relic of War ("Local play detected. This game is sitelocked") and Don't Escape: a game that asks where it runs
	// got file:///game.swf. port.json "translated": {"url"} gives the address it was published at, as Flashpoint's local server does.
	// In Flash loaderInfo.url is the SWF's address, LocalConnection.domain its host ("localhost" for a file) and
	// Security.pageDomain the page's site (null for a file).
	public class T_GameUrl
	{
		public static function run():void
		{
			say();
			LoaderInfo.gameUrl = "http://armorgames.com/relicofwar/relic-of-war-13364.swf";
			say();
			trace(URLLoader.isLocal("http://armorgames.com/relicofwar/levels/1.xml"), URLLoader.gameFile("http://armorgames.com/relicofwar/levels/1.xml"));
			trace(URLLoader.isLocal("http://armorgames.com/other/1.xml"), URLLoader.isLocal("data/1.xml"));
			LoaderInfo.gameUrl = "file:///game.swf";
			say();
		}

		private static function say():void
		{
			var s:LoaderInfo = new LoaderInfo(); // (the SWF's own is made once, with the stage)
			trace(s.url, s.loaderURL, new LocalConnection().domain, Security.sandboxType, Security.pageDomain);
			trace(s.url.split("/")[2]);
		}
	}
}
