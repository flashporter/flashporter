// flash.external.ExternalInterface: there is no web page around the console's program
// (available = false). A program that calls the page all the same gets Error #2067, as from Flash Player without a browser: it
// has a catch for that, and took the null of before for an answer.
// ADAPTATION: a game that was published at an address (LoaderInfo.gameUrl) expects its page: its calls answer null, as those of
// a page without that function.
package flash.external
{
	import flash.display.LoaderInfo;

	public final class ExternalInterface
	{
		public static const available:Boolean = false;
		public static var marshallExceptions:Boolean = false;
		public static const objectID:String = null;

		private static function check():void
		{
			if (LoaderInfo.gameHost() == "")
				throw new Error("Error #2067: The ExternalInterface is not available in this container. ExternalInterface requires Internet Explorer ActiveX, Firefox, Mozilla 1.7.5 and greater, or other browsers that support NPRuntime.", 2067);
		}

		public static function call(functionName:String, ...args):*
		{
			check();
			return null;
		}

		public static function addCallback(functionName:String, closure:Function):void
		{
			check();
		}
	}
}
