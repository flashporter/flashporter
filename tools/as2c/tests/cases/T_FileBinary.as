// flash.filesystem (2026-12-23): a file kept text only (its bytes went through a String: cut at a zero byte, other bytes changed),
// getDirectoryListing was always empty, a directory was there only in the run that made it, and readObject, writeObject,
// getRelativePath, createTempFile and the Async methods were missing.
package {
	import flash.display.Stage;
	import flash.errors.IOError;
	import flash.events.Event;
	import flash.events.FileListEvent;
	import flash.events.IOErrorEvent;
	import flash.filesystem.File;
	import flash.filesystem.FileMode;
	import flash.filesystem.FileStream;
	import flash.utils.ByteArray;
	import flash.utils.getTimer;

	public class T_FileBinary {
		private static var stage:Stage = new Stage();

		private static function frame():void {
			var t0:int = getTimer();
			while (getTimer() < t0 + 3) {}
			stage.enterFrame();
		}

		private static function write(f:File, ...values):void {
			var s:FileStream = new FileStream();
			s.open(f, FileMode.WRITE);
			for each (var b:int in values)
				s.writeByte(b);
			s.close();
		}

		private static function show(f:File):void {
			var s:FileStream = new FileStream(), out:Array = [];
			s.open(f, FileMode.READ);
			while (s.bytesAvailable > 0)
				out.push(s.readUnsignedByte());
			s.close();
			trace(f.nativePath, f.size, out);
		}

		private static function names(list:Array):String {
			var out:Array = [];
			for each (var f:File in list)
				out.push(f.name + (f.isDirectory ? "/" : ""));
			return out.join(" ");
		}

		private static function error(f:Function):void {
			try {
				f();
				trace("no error");
			} catch (e:IOError) {
				trace("IOError", e.errorID);
			}
		}

		public static function run():void {
			var dir:File = File.applicationStorageDirectory.resolvePath("levels");
			trace(dir.exists, dir.isDirectory);
			error(function():void { dir.getDirectoryListing(); });
			write(dir.resolvePath("one.bin"), 1, 0, 200, 255, 0, 7);
			write(dir.resolvePath("deep/two.bin"), 0);
			write(dir.resolvePath("deep/more/three 3.bin"), 9);
			show(dir.resolvePath("one.bin"));
			show(dir.resolvePath("deep/two.bin"));
			trace(dir.exists, dir.isDirectory, dir.resolvePath("deep").isDirectory, dir.resolvePath("one.bin").isDirectory);
			dir.resolvePath("empty").createDirectory();
			trace(names(dir.getDirectoryListing()));
			trace(names(dir.resolvePath("deep").getDirectoryListing()), "|", names(dir.resolvePath("empty").getDirectoryListing()));

			// add at the end, change in place
			var s:FileStream = new FileStream();
			s.open(dir.resolvePath("one.bin"), FileMode.APPEND);
			s.writeByte(128);
			s.close();
			s.open(dir.resolvePath("one.bin"), FileMode.UPDATE);
			s.position = 1;
			s.writeByte(77);
			s.close();
			show(dir.resolvePath("one.bin"));

			var save:File = File.applicationStorageDirectory.resolvePath("save.dat");
			s.open(save, FileMode.WRITE);
			s.writeObject({name: "Ayşe", score: [1, 2.5]});
			s.close();
			s.open(save, FileMode.READ);
			var o:Object = s.readObject();
			trace(o.name, o.score, s.bytesAvailable);
			s.close();

			// directories as a whole
			var copy:File = File.documentsDirectory.resolvePath("copy");
			dir.copyTo(copy);
			show(copy.resolvePath("deep/more/three 3.bin"));
			error(function():void { copy.deleteDirectory(); });
			copy.deleteDirectory(true);
			trace(copy.exists, copy.resolvePath("one.bin").exists, dir.exists);
			error(function():void { copy.deleteDirectory(true); });
			dir.resolvePath("deep").moveTo(dir.resolvePath("moved"));
			trace(names(dir.getDirectoryListing()));

			trace(File.applicationStorageDirectory.getRelativePath(dir.resolvePath("one.bin")), dir.getRelativePath(save), dir.getRelativePath(save, true),
				dir.getRelativePath(dir) == "");
			var t:File = File.createTempFile(), u:File = File.createTempDirectory();
			trace(t.exists, t.size, t.nativePath != File.createTempFile().nativePath, u.isDirectory);

			// with events
			dir.addEventListener(FileListEvent.DIRECTORY_LISTING, function(e:FileListEvent):void { trace("listing", names(e.files)); });
			dir.addEventListener(Event.COMPLETE, function(e:Event):void { trace("complete", dir.exists); });
			dir.addEventListener(IOErrorEvent.IO_ERROR, function(e:IOErrorEvent):void { trace("ioError", e.errorID); });
			dir.getDirectoryListingAsync();
			frame();
			dir.deleteDirectoryAsync(true);
			frame();
			dir.getDirectoryListingAsync();
			frame();
			s.addEventListener(Event.CLOSE, function(e:Event):void { trace("closed"); });
			s.openAsync(save, FileMode.READ);
			s.close();
			frame();
		}
	}
}
