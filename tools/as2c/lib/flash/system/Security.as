// flash.system.Security: no network sandbox on the console; the file runs as a trusted local file.
package flash.system
{
	import flash.display.LoaderInfo;

	public final class Security
	{
		public static const APPLICATION:String = "application";
		public static const LOCAL_TRUSTED:String = "localTrusted";
		public static const LOCAL_WITH_FILE:String = "localWithFile";
		public static const LOCAL_WITH_NETWORK:String = "localWithNetwork";
		public static const REMOTE:String = "remote";

		public static var exactSettings:Boolean = true;
		public static var disableAVM1Loading:Boolean = false;

		public static function get sandboxType():String { return LoaderInfo.gameHost() == "" ? LOCAL_TRUSTED : REMOTE; }

		// the page the SWF is in: the site's own, null for a local file
		public static function get pageDomain():String
		{
			var host:String = LoaderInfo.gameHost();
			return host == "" ? null : LoaderInfo.gameUrl.split("://")[0] + "://" + host + "/";
		}

		public static function allowDomain(...domains):void {}
		public static function allowInsecureDomain(...domains):void {}
		public static function loadPolicyFile(url:String):void {}
		public static function showSettings(panel:String = "default"):void {}
	}
}
