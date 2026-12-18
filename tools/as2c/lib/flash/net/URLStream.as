// flash.net.URLStream: the game's own files are read whole (complete at once); the network: IO_ERROR.
package flash.net
{
	import flash.events.Event;
	import flash.events.EventDispatcher;
	import flash.events.IOErrorEvent;
	import flash.utils.ByteArray;
	import flash.utils.TimerQueue;

	public class URLStream extends EventDispatcher
	{
		private var _bytes:ByteArray = new ByteArray();
		private var _endian:String = "bigEndian";
		private var _loading:int = 0;
		public var connected:Boolean = false;
		public var objectEncoding:uint = 3;

		public function get endian():String { return _endian; }
		public function set endian(value:String):void { _endian = value; _bytes.endian = value; }

		public function URLStream()
		{
			super();
		}

		public function load(request:URLRequest):void
		{
			// the file whole and binary: a text read stops at a NUL byte and changes what is not UTF-8
			var data:ByteArray = URLLoader.isLocal(request.url) ? NativeFile.readBytes(URLLoader.gameFile(request.url)) : null;
			var self:URLStream = this;
			var id:int = ++_loading;
			TimerQueue.add(function():void {
				if (id != self._loading)
					return;
				if (data == null) {
					self.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2032: Stream Error. URL: " + request.url, 2032));
					return;
				}
				self._bytes = data;
				self._bytes.endian = self._endian;
				self._bytes.position = 0;
				self.connected = true;
				self.dispatchEvent(new Event(Event.OPEN));
				if (id != self._loading)
					return;
				self.dispatchEvent(new Event(Event.COMPLETE));
			}, 0, [], false);
		}

		public function get bytesAvailable():uint { return _bytes.bytesAvailable; }
		public function readBytes(bytes:ByteArray, offset:uint = 0, length:uint = 0):void { _bytes.readBytes(bytes, offset, length); }
		public function readUTFBytes(length:uint):String { return _bytes.readUTFBytes(length); }
		public function readUnsignedByte():uint { return _bytes.readUnsignedByte(); }
		public function readInt():int { return _bytes.readInt(); }
		public function close():void { _loading++; connected = false; }
	}
}
