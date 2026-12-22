package
{
	import flash.display.Loader;
	import flash.system.LoaderContext;
	import flash.utils.ByteArray;

	// 2026-12-22, Samorost 1: LoaderContext.parameters is what contentLoaderInfo.parameters holds for the loaded file.
	// It stayed an empty object, and the game kept its texture under the name "undefined". A load without them has none
	// of the last load's.
	public class T_LoaderParameters
	{
		public static function run():void
		{
			var l:Loader = new Loader();
			var c:LoaderContext = new LoaderContext();
			c.parameters = {id: "Gui"};
			l.loadBytes(new ByteArray(), c);
			trace(l.contentLoaderInfo.parameters.id);
			l.loadBytes(new ByteArray(), new LoaderContext());
			trace(l.contentLoaderInfo.parameters.id);
			l.loadBytes(new ByteArray());
			trace(l.contentLoaderInfo.parameters != null);
			l.close();
		}
	}
}
