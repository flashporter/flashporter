// flash.filesystem.File (Adobe AIR). The console has one place for a program's own files: its data
// folder (as SharedObject). A File is a path; its contents live there under that path, any bytes
// (NativeFile.readDataBytes / writeDataBytes; FileStream reads and writes them). The AIR directories
// (applicationStorageDirectory, userDirectory, documentsDirectory...) are names inside it.
// A directory is there while a file is in it, or since createDirectory in this run: the data folder itself has none.
// What is in applicationDirectory came with the program: the game's own data (port/files/<path>), any bytes, only read
// (FileStream). ADAPTATION: it cannot be listed (getDirectoryListing gives an empty list for it).
package flash.filesystem
{
	import flash.errors.IOError;
	import flash.events.Event;
	import flash.events.FileListEvent;
	import flash.events.IOErrorEvent;
	import flash.net.FileReference;
	import flash.utils.ByteArray;
	import flash.utils.setTimeout;

	public class File extends FileReference
	{
		public static const separator:String = "/";
		public static const lineEnding:String = "\n";
		public static const systemCharset:String = "utf-8";
		public static const permissionStatus:String = "granted";

		private static var made:Object = {};

		public var nativePath:String = "";
		public var isHidden:Boolean = false;
		public var isPackage:Boolean = false;
		public var isSymbolicLink:Boolean = false;
		public var downloaded:Boolean = false;
		public var preventBackup:Boolean = false;

		public function File(path:String = null)
		{
			super();
			if (path != null)
				nativePath = path;
			name = nativePath.substr(nativePath.lastIndexOf("/") + 1);
			var dot:int = name.lastIndexOf(".");
			extension = dot >= 0 ? name.substr(dot + 1) : null;
		}

		public function get isDirectory():Boolean { return made[nativePath] == true || inside().length > 0; }

		// the names of the files somewhere in it, without its own
		private function inside():Array
		{
			var out:Array = [];
			if (nativePath == "" || applicationPath(nativePath) != null)
				return out;
			for each (var file:String in NativeFile.dataNames().split("\n"))
				if (file.indexOf(nativePath + "/") == 0)
					out.push(file.substr(nativePath.length + 1));
			return out;
		}

		// what is in this file, null when it is not there
		internal static function read(path:String):ByteArray
		{
			var own:String = applicationPath(path);
			return own != null ? NativeFile.readBytes(own) : NativeFile.readDataBytes(path);
		}

		private static function noFile():void
		{
			throw new IOError("Error #3003: File or directory does not exist.", 3003);
		}

		public static function get applicationDirectory():File { return dir("app"); }
		public static function get applicationStorageDirectory():File { return dir("app-storage"); }
		public static function get userDirectory():File { return dir("user"); }
		public static function get documentsDirectory():File { return dir("documents"); }
		public static function get desktopDirectory():File { return dir("desktop"); }
		public static function get cacheDirectory():File { return dir("cache"); }

		// the path in the game's data of a file of the application's folder, null for another
		internal static function applicationPath(path:String):String
		{
			return path != null && path.substr(0, 4) == "app/" ? path.substr(4) : null;
		}

		override public function get size():Number
		{
			var own:String = applicationPath(nativePath);
			var n:Number = own != null ? NativeFile.sizeOf(own) : NativeFile.dataSize(nativePath);
			if (n < 0 && isDirectory)
				return 0;
			if (n < 0)
				noFile();
			return n;
		}

		private static function dir(path:String):File
		{
			made[path] = true;
			return new File(path);
		}

		public function get url():String { return "file:///" + nativePath; }

		public function get exists():Boolean
		{
			var own:String = applicationPath(nativePath);
			return (own != null ? NativeFile.sizeOf(own) : NativeFile.dataSize(nativePath)) >= 0 || isDirectory;
		}

		public function get parent():File
		{
			var at:int = nativePath.lastIndexOf("/");
			return at > 0 ? new File(nativePath.substr(0, at)) : null;
		}

		public function resolvePath(path:String):File
		{
			if (path.charAt(0) == "/")
				return new File(path);
			var base:String = nativePath;
			while (base.length > 0 && base.charAt(base.length - 1) == "/")
				base = base.substr(0, base.length - 1);
			while (path.length > 0 && path.charAt(path.length - 1) == "/")
				path = path.substr(0, path.length - 1);
			return new File(base.length > 0 ? base + "/" + path : path);
		}

		public function createDirectory():void
		{
			made[nativePath] = true;
		}

		public function copyTo(newLocation:FileReference, overwrite:Boolean = false):void
		{
			// AIR throws IOError and changes nothing when the source is missing or the destination exists
			// without overwrite (it returned silently, and moveTo then deleted the source: audit AUD-039)
			var to:File = newLocation as File;
			if (to == null)
				throw new ArgumentError("Error #2007: Parameter newLocation must be non-null.", 2007);
			var all:Array = inside();
			if (!exists)
				noFile();
			if (!overwrite && to.exists)
				throw new IOError("Error #3006: The destination already exists.", 3006);
			if (isDirectory) {
				// a directory takes the place of what was there
				if (to.exists && to.nativePath != nativePath)
					to.remove();
				made[to.nativePath] = true;
				for each (var file:String in all)
					write(to.nativePath + "/" + file, read(nativePath + "/" + file));
			} else
				write(to.nativePath, read(nativePath));
		}

		private static function write(path:String, bytes:ByteArray):void
		{
			if (!NativeFile.writeDataBytes(path, bytes))
				throw new IOError("Error #3013: Cannot write the file.", 3013);
		}

		public function moveTo(newLocation:FileReference, overwrite:Boolean = false):void
		{
			copyTo(newLocation, overwrite);
			remove();
		}

		private function remove():void
		{
			if (isDirectory)
				deleteDirectory(true);
			else
				deleteFile();
		}

		public function deleteFile():void
		{
			if (!NativeFile.deleteData(nativePath))
				noFile();
		}

		// a directory with something in it goes only when that is said
		public function deleteDirectory(deleteDirectoryContents:Boolean = false):void
		{
			var all:Array = inside();
			if (!isDirectory)
				noFile();
			if (all.length > 0 && !deleteDirectoryContents)
				throw new IOError("Error #3010: Directory is not empty.", 3010);
			for each (var file:String in all)
				NativeFile.deleteData(nativePath + "/" + file);
			for (var path:String in made)
				if (path == nativePath || path.indexOf(nativePath + "/") == 0)
					delete made[path];
		}

		// the files and directories in it, not what is in those
		public function getDirectoryListing():Array
		{
			if (applicationPath(nativePath + "/") != null)
				return [];
			if (!isDirectory)
				noFile();
			var names:Array = inside(), seen:Object = {}, out:Array = [];
			for (var path:String in made)
				if (path.indexOf(nativePath + "/") == 0)
					names.push(path.substr(nativePath.length + 1));
			for each (var name:String in names) {
				name = name.split("/")[0];
				if (seen[name] != true) {
					seen[name] = true;
					out.push(resolvePath(name));
				}
			}
			out.sortOn("nativePath");
			return out;
		}

		// the same, done at once and told with the next frame: Event.COMPLETE or an IOErrorEvent
		private function later(what:Function, told:Function = null):void
		{
			var error:IOError = null;
			try {
				what();
			} catch (e:IOError) {
				error = e;
			}
			setTimeout(function():void {
				dispatchEvent(error != null ? new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, error.message, error.errorID) :
					told != null ? told() : new Event(Event.COMPLETE));
			}, 0);
		}

		public function copyToAsync(newLocation:FileReference, overwrite:Boolean = false):void
		{
			later(function():void { copyTo(newLocation, overwrite); });
		}

		public function moveToAsync(newLocation:FileReference, overwrite:Boolean = false):void
		{
			later(function():void { moveTo(newLocation, overwrite); });
		}

		public function deleteFileAsync():void { later(function():void { deleteFile(); }); }

		public function deleteDirectoryAsync(deleteDirectoryContents:Boolean = false):void
		{
			later(function():void { deleteDirectory(deleteDirectoryContents); });
		}

		public function getDirectoryListingAsync():void
		{
			var list:Array;
			later(function():void { list = getDirectoryListing(); },
				function():Event { return new FileListEvent(FileListEvent.DIRECTORY_LISTING, false, false, list); });
		}

		private static function temporary(ending:String):File
		{
			var n:int = 0, out:File;
			do
				out = new File("temp/fla" + (++n) + ending);
			while (out.exists);
			return out;
		}

		// an empty file, or a directory, with a name of its own
		public static function createTempFile():File
		{
			var out:File = temporary(".tmp");
			write(out.nativePath, new ByteArray());
			return out;
		}

		public static function createTempDirectory():File
		{
			var out:File = temporary("");
			out.createDirectory();
			return out;
		}

		// the way from this directory to ref: "" for itself, null when ref is not in it (useDotDot: then with ".." up to a common one)
		public function getRelativePath(ref:FileReference, useDotDot:Boolean = false):String
		{
			var to:Array = (ref as File).nativePath.split("/"), from:Array = nativePath.split("/");
			var same:int = 0;
			while (same < to.length && same < from.length && to[same] == from[same])
				same++;
			if (same < from.length && (!useDotDot || same == 0))
				return null;
			var out:Array = to.slice(same);
			for (var i:int = same; i < from.length; i++)
				out.unshift("..");
			return out.join("/");
		}

		public function clone():File
		{
			return new File(nativePath);
		}

		public function canonicalize():void {}
	}
}
