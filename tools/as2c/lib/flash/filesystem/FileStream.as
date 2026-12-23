// flash.filesystem.FileStream (Adobe AIR). A file of the application's own folder (File.applicationDirectory: what the
// program came with) is read from the game's data a piece at a time, whatever is in it (Samorost 1's levels are 7 MB).
// Any other File is the player's data: any bytes (see File), read into a ByteArray on open, written back on close.
// A missing file opened to read: Flash's IOError #3003.
package flash.filesystem
{
	import flash.errors.EOFError;
	import flash.errors.IllegalOperationError;
	import flash.errors.IOError;
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.ProgressEvent;
	import flash.utils.ByteArray;
	import flash.utils.setTimeout;

	public class FileStream extends EventDispatcher
	{
		private static const PIECE:uint = 32768;

		private var file:File;
		private var mode:String;
		private var bytes:ByteArray;       // the text; of an application file the bytes from `base` on
		private var own:String;            // an application file: its path in the game's data
		private var base:uint = 0;
		private var size:uint = 0;
		private var _endian:String = "bigEndian";
		private var _encoding:uint = 3;
		private var async:Boolean = false;
		public var readAhead:Number = Infinity; // (openAsync has everything there at once)

		public function FileStream()
		{
			super();
		}

		public function open(file:File, fileMode:String):void
		{
			this.file = file;
			mode = fileMode;
			own = File.applicationPath(file.nativePath);
			bytes = new ByteArray();
			bytes.endian = _endian;
			bytes.objectEncoding = _encoding;
			base = 0;
			async = false;
			if (own != null) {
				var n:int = NativeFile.sizeOf(own);
				if (fileMode != FileMode.READ) {
					bytes = null;
					throw new SecurityError("Error #3013: File or directory is in use."); // (the folder cannot be written)
				}
				if (n < 0) {
					bytes = null;
					throw new IOError("Error #3003: File or directory does not exist.", 3003);
				}
				size = n;
				return;
			}
			var there:ByteArray = fileMode == FileMode.WRITE ? null : NativeFile.readDataBytes(file.nativePath);
			if (there == null && fileMode == FileMode.READ)
				throw new IOError("Error #3003: File or directory does not exist.", 3003);
			if (there != null) {
				bytes.writeBytes(there);
				bytes.position = fileMode == FileMode.APPEND ? bytes.length : 0;
			}
		}

		// everything is there at once; a program that reads when it is told to gets its events after this call
		public function openAsync(file:File, fileMode:String):void
		{
			open(file, fileMode);
			async = true;
			setTimeout(opened, 0, file);
		}

		private function opened(which:File):void
		{
			if (bytes == null || file != which || mode != FileMode.READ && mode != FileMode.UPDATE)
				return;
			var all:Number = position + bytesAvailable;
			dispatchEvent(new ProgressEvent(ProgressEvent.PROGRESS, false, false, all, all));
			if (bytes != null && file == which)
				dispatchEvent(new Event(Event.COMPLETE));
		}

		public function close():void
		{
			if (bytes != null && own == null && mode != FileMode.READ) {
				if (!NativeFile.writeDataBytes(file.nativePath, bytes)) {
					bytes = null;
					throw new IOError("Error #3004: Insufficient file space.", 3004);
				}
			}
			if (async && bytes != null)
				setTimeout(dispatchEvent, 0, new Event(Event.CLOSE));
			bytes = null;
		}

		public function get endian():String { return _endian; }
		public function set endian(value:String):void
		{
			_endian = value;
			if (bytes != null)
				bytes.endian = value;
		}

		public function get objectEncoding():uint { return _encoding; }
		public function set objectEncoding(value:uint):void
		{
			_encoding = value;
			if (bytes != null)
				bytes.objectEncoding = value;
		}

		public function get bytesAvailable():uint
		{
			if (bytes == null)
				return 0;
			var at:Number = position;
			return own == null ? bytes.bytesAvailable : at < size ? size - at : 0;
		}

		public function get position():Number { return bytes != null ? base + bytes.position : 0; }
		public function set position(value:Number):void
		{
			if (bytes == null)
				return;
			var at:uint = uint(value);
			if (own != null && (at < base || at > base + bytes.length)) {
				base = at;
				bytes.length = 0;
			}
			bytes.position = at - base;
		}

		public function readUTFBytes(length:uint):String { return stream(length).readUTFBytes(length); }
		public function readMultiByte(length:uint, charSet:String):String { return stream(length).readMultiByte(length, charSet); }
		public function readUTF():String
		{
			var at:Number = position;
			var n:uint = stream(2).readUnsignedShort();
			position = at;
			return stream(2 + n).readUTF();
		}
		public function readBoolean():Boolean { return stream(1).readBoolean(); }
		public function readByte():int { return stream(1).readByte(); }
		public function readUnsignedByte():uint { return stream(1).readUnsignedByte(); }
		public function readShort():int { return stream(2).readShort(); }
		public function readUnsignedShort():uint { return stream(2).readUnsignedShort(); }
		public function readInt():int { return stream(4).readInt(); }
		public function readUnsignedInt():uint { return stream(4).readUnsignedInt(); }
		public function readFloat():Number { return stream(4).readFloat(); }
		public function readDouble():Number { return stream(8).readDouble(); }

		public function readBytes(target:ByteArray, offset:uint = 0, length:uint = 0):void
		{
			var s:ByteArray = stream();
			if (own == null) {
				s.readBytes(target, offset, length);
				return;
			}
			var at:uint = position;
			if (length == 0)
				length = bytesAvailable;
			if (length > bytesAvailable)
				throw new EOFError("Error #2030: End of file was encountered.", 2030);
			if (length == 0)
				return;
			if (!NativeFile.readPart(own, at, target, offset, length))
				throw new IOError("Error #3003: File or directory does not exist.", 3003);
			position = at + length;
		}

		// (an object of an application file: everything from here on is read first)
		public function readObject():* { return stream(bytesAvailable).readObject(); }
		public function writeObject(object:*):void { written().writeObject(object); }

		public function writeUTFBytes(value:String):void { written().writeUTFBytes(value); }
		public function writeMultiByte(value:String, charSet:String):void { written().writeMultiByte(value, charSet); }
		public function writeUTF(value:String):void { written().writeUTF(value); }
		public function writeBoolean(value:Boolean):void { written().writeBoolean(value); }
		public function writeByte(value:int):void { written().writeByte(value); }
		public function writeShort(value:int):void { written().writeShort(value); }
		public function writeInt(value:int):void { written().writeInt(value); }
		public function writeUnsignedInt(value:uint):void { written().writeUnsignedInt(value); }
		public function writeFloat(value:Number):void { written().writeFloat(value); }
		public function writeDouble(value:Number):void { written().writeDouble(value); }
		public function writeBytes(source:ByteArray, offset:uint = 0, length:uint = 0):void { written().writeBytes(source, offset, length); }
		public function truncate():void
		{
			if (bytes == null || mode == FileMode.READ)
				throw new IllegalOperationError("Error #2037: Functions called in incorrect sequence, or earlier call was unsuccessful.", 2037);
			bytes.length = bytes.position;
		}

		// the bytes of an open stream: a read or write after close() (or before open) is AIR's IOError, not a #1009 on
		// the null ByteArray (audit NK5). So is a read of a stream opened with WRITE or APPEND and a write of one opened
		// with READ (AIR's reference, T_FileStreamMode; it gives the error's type, not its number)
		private function written():ByteArray
		{
			if (bytes == null || mode == FileMode.READ)
				throw new IOError("Error #2029: This URLStream object does not have a stream opened.", 2029);
			return bytes;
		}

		// need: how many bytes are read from it now
		private function stream(need:uint = 0):ByteArray
		{
			if (bytes == null || mode == FileMode.WRITE || mode == FileMode.APPEND)
				throw new IOError("Error #2029: This URLStream object does not have a stream opened.", 2029);
			if (own != null && bytes.length - bytes.position < need) {
				var at:uint = base + bytes.position;
				var n:uint = at < size ? size - at : 0;
				if (n >= need) {
					n = Math.min(n, Math.max(need, PIECE));
					bytes.length = n;
					if (!NativeFile.readPart(own, at, bytes, 0, n))
						throw new IOError("Error #3003: File or directory does not exist.", 3003);
					base = at;
					bytes.position = 0;
				}
			}
			return bytes;
		}
	}
}
