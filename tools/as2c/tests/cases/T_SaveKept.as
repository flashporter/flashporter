package
{
	import flash.filesystem.File;
	import flash.net.SharedObject;

	// Flash writes every local save when the program ends. A console program is switched off, so the player asks
	// SharedObject.keep() now and then: a save that changed and that the game itself never writes (no flush(), no
	// close()) is written. Lume's "Save" only set data: nothing was ever in its file (2026-12-22).
	public class T_SaveKept
	{
		private static function clean(name:String):void
		{
			var f:File = new File(name);
			if (f.exists)
				f.deleteFile();
		}

		private static function there(name:String):Boolean
		{
			return new File(SharedObject.fileName(name)).exists;
		}

		public static function run():void
		{
			clean(SharedObject.fileName("as2c_kept"));
			clean(SharedObject.fileName("as2c_own"));
			var so:SharedObject = SharedObject.getLocal("as2c_kept");
			SharedObject.keep();
			trace("nothing in it:", there("as2c_kept"));
			so.data.camera = "camera2";
			SharedObject.keep();
			trace("a text:", there("as2c_kept"));
			clean(SharedObject.fileName("as2c_kept"));
			SharedObject.keep();
			trace("unchanged:", there("as2c_kept"));
			so.data.list = [1, {deep: 1}];
			SharedObject.keep();
			trace("an Array:", there("as2c_kept"));
			clean(SharedObject.fileName("as2c_kept"));
			so.data.list[1].deep = 2;
			SharedObject.keep();
			trace("deep in it:", there("as2c_kept"));
			clean(SharedObject.fileName("as2c_kept"));
			delete so.data.list;
			SharedObject.keep();
			trace("one less:", there("as2c_kept"));
			// a game that writes its saves itself: when, is its own affair
			var own:SharedObject = SharedObject.getLocal("as2c_own");
			own.data.a = 1;
			own.flush();
			clean(SharedObject.fileName("as2c_own"));
			own.data.a = 2;
			SharedObject.keep();
			trace("flushed by the game:", there("as2c_own"));
		}
	}
}
