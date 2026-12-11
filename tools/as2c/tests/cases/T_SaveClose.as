package
{
	import flash.filesystem.File;
	import flash.net.SharedObject;

	// close() writes a local save, as Flash does ("when you call SharedObject.clear() or SharedObject.close()",
	// flush's documentation). Level Up! saves its progress with close() alone and never calls flush(): the
	// library's empty close() wrote no file, so the progress was gone when the game was closed (2026-12-11).
	public class T_SaveClose
	{
		private static function clean(name:String):void
		{
			var f:File = new File(name);
			if (f.exists)
				f.deleteFile();
		}

		public static function run():void
		{
			var name:String = SharedObject.fileName("as2c_close");
			clean(name);
			var so:SharedObject = SharedObject.getLocal("as2c_close");
			so.data.main = {gems: 12, levels: [1, 2]};
			trace(new File(name).exists);
			so.close();
			trace(new File(name).exists);
			// closed and opened again in the same run: the same data
			var again:SharedObject = SharedObject.getLocal("as2c_close");
			trace(again.data.main.gems, again.data.main.levels.length);
		}
	}
}
