// flash.net.NetStream: the console plays no video files and no streams (flash/video_decode.c knows a SWF's own videos only): every play
// ends as that of a file that is not there, NetStream.Play.StreamNotFound, and a program goes on as it does then.
// ADAPTATION: appendBytes takes the bytes and shows nothing.
package flash.net
{
	import flash.events.EventDispatcher;
	import flash.events.NetStatusEvent;
	import flash.media.SoundTransform;
	import flash.utils.ByteArray;
	import flash.utils.TimerQueue;

	public class NetStream extends EventDispatcher
	{
		public static const CONNECT_TO_FMS:String = "connectToFMS";
		public static const DIRECT_CONNECTIONS:String = "directConnections";

		public var client:Object;
		public var checkPolicyFile:Boolean = false;
		public var bufferTime:Number = 0.1;
		public var bufferTimeMax:Number = 0;
		public var backBufferTime:Number = 30;
		public var inBufferSeek:Boolean = false;
		public var maxPauseBufferTime:Number = 30;
		public var useHardwareDecoder:Boolean = true;
		public var soundTransform:SoundTransform = new SoundTransform();
		private var _connection:NetConnection;

		public function NetStream(connection:NetConnection, peerID:String = "connectToFMS")
		{
			super();
			if (connection == null || !connection.connected)
				throw new ArgumentError("Error #2126: NetConnection object must be connected.", 2126);
			_connection = connection;
			client = this;
		}

		public function get time():Number { return 0; }
		public function get bytesLoaded():uint { return 0; }
		public function get bytesTotal():uint { return 0; }
		public function get bufferLength():Number { return 0; }
		public function get backBufferLength():Number { return 0; }
		public function get currentFPS():Number { return 0; }
		public function get decodedFrames():uint { return 0; }
		public function get liveDelay():Number { return 0; }
		public function get objectEncoding():uint { return _connection.objectEncoding; }

		// a name, or null for bytes the program gives itself (appendBytes)
		public function play(...arguments):void
		{
			if (arguments.length == 0)
				throw new ArgumentError("Error #1063: Argument count mismatch on flash.net::NetStream/play(). Expected 1, got 0.", 1063);
			if (arguments[0] == null || arguments[0] === false)
				return;
			var name:String = String(arguments[0]), self:NetStream = this;
			TimerQueue.add(function():void {
				self.dispatchEvent(new NetStatusEvent(NetStatusEvent.NET_STATUS, false, false,
					{code: "NetStream.Play.StreamNotFound", level: "error", details: name, clientid: 0}));
			}, 0, [], false);
		}

		public function pause():void {}
		public function resume():void {}
		public function togglePause():void {}
		public function seek(offset:Number):void {}
		public function step(frames:int):void {}
		public function close():void {}
		public function dispose():void {}
		public function appendBytes(bytes:ByteArray):void {}
		public function appendBytesAction(netStreamAppendBytesAction:String):void {}
		public function attachCamera(theCamera:Object, snapshotMilliseconds:int = -1):void {}
		public function attachAudio(microphone:Object):void {}
		public function publish(name:String = null, type:String = null):void {}
		public function send(handlerName:String, ...arguments):void {}
		public function receiveAudio(flag:Boolean):void {}
		public function receiveVideo(flag:Boolean):void {}
		public function receiveVideoFPS(FPS:Number):void {}
	}
}
