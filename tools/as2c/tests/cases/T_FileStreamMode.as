package
{
	import flash.errors.IllegalOperationError;
	import flash.errors.IOError;
	import flash.filesystem.File;
	import flash.filesystem.FileMode;
	import flash.filesystem.FileStream;

	// FileStream's mode (AIR's reference): reading a stream opened with WRITE or APPEND and writing one opened with
	// READ are IOErrors, truncate on a READ stream is IllegalOperationError. All three went through silently.
	// (Only the types are checked: AIR's reference gives no numbers.)
	public class T_FileStreamMode
	{
		public static function run():void
		{
			var f:File = File.applicationStorageDirectory.resolvePath("mode_stream.txt");
			var s:FileStream = new FileStream();
			s.open(f, FileMode.WRITE);
			s.writeUTFBytes("abc");
			trace(reading(s));
			s.truncate();
			s.close();
			s.open(f, FileMode.APPEND);
			trace(reading(s));
			s.close();
			s.open(f, FileMode.READ);
			try {
				s.writeUTFBytes("x");
				trace("no error");
			} catch (e:IOError) {
				trace("write: IOError");
			}
			try {
				s.truncate();
				trace("no error");
			} catch (e2:IllegalOperationError) {
				trace("truncate: IllegalOperationError");
			}
			trace(reading(s));
			s.close();
			s.open(f, FileMode.UPDATE);
			trace(reading(s));
			s.writeUTFBytes("");
			s.close();
		}

		private static function reading(s:FileStream):String
		{
			try {
				s.readUTFBytes(0);
			} catch (e:IOError) {
				return "read: IOError";
			}
			return "read: fine";
		}
	}
}
