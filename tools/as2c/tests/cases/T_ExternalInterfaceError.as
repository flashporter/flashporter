// flash.external.ExternalInterface without a page (2026-12-23): Flash Player throws Error #2067; call() gave null and a program
// that catches the error to go on without its site took the null for the site's answer.
package {
	import flash.display.LoaderInfo;
	import flash.external.ExternalInterface;

	public class T_ExternalInterfaceError {
		private static function go(f:Function):void {
			try {
				trace(f());
			} catch (e:Error) {
				trace("error", e.errorID);
			}
		}

		public static function run():void {
			trace(ExternalInterface.available, ExternalInterface.objectID);
			go(function():* { return ExternalInterface.call("getPlayer", 1); });
			go(function():* { ExternalInterface.addCallback("pause", function():void {}); return "added"; });
			var was:String = LoaderInfo.gameUrl;
			LoaderInfo.gameUrl = "http://www.example.com/games/game.swf";
			go(function():* { return ExternalInterface.call("getPlayer", 1); });
			LoaderInfo.gameUrl = was;
		}
	}
}
