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
		public var connected:Boolean = false;
		public var endian:String = "bigEndian";
		public var objectEncoding:uint = 3;

		public function URLStream()
		{
			super();
		}

		public function load(request:URLRequest):void
		{
			// the file whole and binary: a text read stops at a NUL byte and changes what is not UTF-8
			var data:ByteArray = URLLoader.isLocal(request.url) ? NativeFile.readBytes(request.url) : null;
			var self:URLStream = this;
			TimerQueue.add(function():void {
				if (data == null) {
					self.dispatchEvent(new IOErrorEvent(IOErrorEvent.IO_ERROR, false, false, "Error #2032: Stream Error. URL: " + request.url, 2032));
					return;
				}
				self._bytes = data;
				self._bytes.position = 0;
				self.connected = true;
				self.dispatchEvent(new Event(Event.OPEN));
				self.dispatchEvent(new Event(Event.COMPLETE));
			}, 0, [], false);
		}

		public function get bytesAvailable():uint { return _bytes.bytesAvailable; }
		public function readBytes(bytes:ByteArray, offset:uint = 0, length:uint = 0):void { _bytes.readBytes(bytes, offset, length); }
		public function readUTFBytes(length:uint):String { return _bytes.readUTFBytes(length); }
		public function readUnsignedByte():uint { return _bytes.readUnsignedByte(); }
		public function readInt():int { return _bytes.readInt(); }
		public function close():void { connected = false; }
	}
}
