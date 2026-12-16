// 2026-12-16: a read or write on a FileStream after close() stopped with #1009 on its null ByteArray; AIR
// throws IOError there, and IllegalOperationError from truncate (audit NK5). (The file is not read back or
// deleted: the five modes of a test run at once and share the data folder.)
package
{
	import flash.errors.IllegalOperationError;
	import flash.errors.IOError;
	import flash.filesystem.File;
	import flash.filesystem.FileMode;
	import flash.filesystem.FileStream;

	public class T_FileStreamClosed
	{
		public static function run():void
		{
			var f:File = File.applicationStorageDirectory.resolvePath("closed_stream.txt");
			var s:FileStream = new FileStream();
			s.open(f, FileMode.WRITE);
			s.writeUTFBytes("abc");
			s.close();
			try {
				s.writeUTFBytes("more");
				trace("no error");
			} catch (e:IOError) {
				trace("write", e.errorID);
			}
			try {
				s.readByte();
				trace("no error");
			} catch (e2:IOError) {
				trace("read", e2.errorID);
			}
			try {
				s.truncate();
				trace("no error");
			} catch (e3:IllegalOperationError) {
				trace("truncate", e3.errorID);
			}
		}
	}
}
