// flash.filesystem.File (Adobe AIR). The console has one place for a program's own files: its data
// folder (as SharedObject). A File is a path; its contents live there under that path
// (NativeFile.readData / writeData; FileStream reads and writes them). The AIR directories
// (applicationStorageDirectory, userDirectory, documentsDirectory...) are names inside it.
// Text files only: the data folder keeps text. What is in applicationDirectory came with the program: the game's own
// data (port/files/<path>), any bytes, only read (FileStream).
package flash.filesystem
{
	import flash.errors.IOError;
	import flash.net.FileReference;

	public class File extends FileReference
	{
		public static const separator:String = "/";
		public static const lineEnding:String = "\n";
		public static const systemCharset:String = "utf-8";
		public static const permissionStatus:String = "granted";

		private static var made:Object = {};

		public var nativePath:String = "";
		public var isDirectory:Boolean = false;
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
			isDirectory = made[nativePath] == true;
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
			var text:String = own == null ? NativeFile.readData(nativePath) : null;
			var n:Number = own != null ? NativeFile.sizeOf(own) : text != null ? NativeFile.textBytes(text) : -1;
			if (n < 0)
				throw new IOError("Error #3003: File or directory does not exist.", 3003);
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
			return made[nativePath] == true || (own != null ? NativeFile.sizeOf(own) >= 0 : NativeFile.readData(nativePath) != null);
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
			isDirectory = true;
		}

		public function copyTo(newLocation:FileReference, overwrite:Boolean = false):void
		{
			// AIR throws IOError and changes nothing when the source is missing or the destination exists
			// without overwrite (it returned silently, and moveTo then deleted the source: audit AUD-039)
			var to:File = newLocation as File;
			if (to == null)
				throw new ArgumentError("Error #2007: Parameter newLocation must be non-null.", 2007);
			var text:String = NativeFile.readData(nativePath);
			if (text == null)
				throw new IOError("Error #3003: File or directory does not exist.", 3003);
			if (!overwrite && to.exists)
				throw new IOError("Error #3006: The destination already exists.", 3006);
			if (!NativeFile.writeData(to.nativePath, text))
				throw new IOError("Error #3013: Cannot write the file.", 3013);
		}

		public function moveTo(newLocation:FileReference, overwrite:Boolean = false):void
		{
			copyTo(newLocation, overwrite);
			deleteFile();
		}

		public function deleteFile():void
		{
			if (!NativeFile.deleteData(nativePath))
				throw new IOError("Error #3003: File or directory does not exist.", 3003);
		}

		public function deleteDirectory(deleteDirectoryContents:Boolean = false):void
		{
			delete made[nativePath];
			isDirectory = false;
		}

		public function getDirectoryListing():Array { return []; }

		public function clone():File
		{
			return new File(nativePath);
		}

		public function canonicalize():void {}
	}
}
