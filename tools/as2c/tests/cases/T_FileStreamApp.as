package
{
	import flash.errors.EOFError;
	import flash.errors.IOError;
	import flash.filesystem.File;
	import flash.filesystem.FileMode;
	import flash.filesystem.FileStream;
	import flash.utils.ByteArray;

	// 2026-12-22, Samorost 1 (its levels are binary files of 7 MB beside the program): a File of the application's own
	// folder was looked for among the saves, and only as text. data/counted.bin (run_tests.py): 25000 big-endian
	// numbers, 0, 1, 2, ...
	public class T_FileStreamApp
	{
		public static function run():void
		{
			var f:File = File.applicationDirectory.resolvePath("data/counted.bin");
			trace(f.exists, f.size, File.applicationDirectory.resolvePath("data/none.bin").exists);
			var s:FileStream = new FileStream();
			s.open(f, FileMode.READ);
			trace(s.endian, s.bytesAvailable, s.position);
			var wrong:int = 0;
			for (var i:int = 0; i < 25000; i++)
				if (s.readUnsignedInt() != i)
					wrong++;
			trace(wrong, s.bytesAvailable, s.position);
			try {
				s.readByte();
				trace("no error");
			} catch (e:EOFError) {
				trace("EOFError", s.position);
			}
			// anywhere, in the other byte order, and across the edge of what is kept
			s.position = 32766;
			trace(s.readUnsignedShort(), s.readInt(), s.position);
			s.endian = "littleEndian";
			s.position = 99996;
			trace(s.readUnsignedInt() == 0xA7610000, s.bytesAvailable);
			s.position = 40;
			var into:ByteArray = new ByteArray();
			into.length = 5;
			s.readBytes(into, 3, 90000);
			into.position = 3 + 80000;
			trace(into.length, into.readInt(), s.position);
			s.readBytes(into);
			trace(into.length, s.bytesAvailable);
			try {
				s.position = 99990;
				s.readBytes(into, 0, 11);
				trace("no error");
			} catch (e2:EOFError) {
				trace("EOFError", s.position);
			}
			s.close();
			try {
				s.open(f, FileMode.WRITE);
				trace("no error");
			} catch (e3:Error) {
				trace("write:", e3 is IOError || e3 is SecurityError);
			}
		}
	}
}
