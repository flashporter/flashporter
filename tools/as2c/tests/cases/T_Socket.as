// flash.net.Socket and XMLSocket (2026-12-23): a real connection to this machine itself. NativeSocket.listen is the server.
// A web page has no sockets (listen is -1 there): every connection fails with ioError.
// main had neither class: a program with one did not translate.
package {
	import flash.display.Stage;
	import flash.errors.EOFError;
	import flash.errors.IOError;
	import flash.events.DataEvent;
	import flash.events.Event;
	import flash.events.IOErrorEvent;
	import flash.events.ProgressEvent;
	import flash.net.NativeSocket;
	import flash.net.SecureSocket;
	import flash.net.Socket;
	import flash.net.XMLSocket;
	import flash.utils.ByteArray;
	import flash.utils.Endian;
	import flash.utils.getTimer;

	public class T_Socket {
		private static var stage:Stage = new Stage();
		private static var log:Array = [];

		private static function hear(e:Event):void {
			log.push(e.type);
			if (e is IOErrorEvent)
				log.push((e as IOErrorEvent).errorID, (e as IOErrorEvent).text);
			if (e is DataEvent)
				log.push((e as DataEvent).data);
		}

		// frames until so much was heard, 5 seconds at most
		private static function frames(count:int):void {
			var t0:int = getTimer();
			while (log.length < count && getTimer() < t0 + 5000)
				stage.enterFrame();
			trace(log.join(" | "));
			log = [];
		}

		private static function accept(server:int):int {
			var t0:int = getTimer(), peer:int = -1;
			while (peer < 0 && getTimer() < t0 + 5000)
				peer = NativeSocket.accept(server);
			return peer;
		}

		private static function error(f:Function):void {
			try {
				f();
				trace("no error");
			} catch (e:Error) {
				trace(e is IOError ? "IOError" : e is EOFError ? "EOFError" : e is SecurityError ? "SecurityError" : "Error", e.errorID);
			}
		}

		private static function binary(server:int):void {
			var s:Socket = new Socket();
			for each (var type:String in [Event.CONNECT, Event.CLOSE, IOErrorEvent.IO_ERROR, ProgressEvent.SOCKET_DATA])
				s.addEventListener(type, hear);
			trace(s.connected, s.bytesAvailable, s.endian, s.timeout);
			error(function():void { s.writeByte(1); });
			error(function():void { s.readByte(); });
			error(function():void { s.flush(); });
			error(function():void { s.close(); });
			error(function():void { s.connect("localhost", 70000); });

			s.connect("127.0.0.1", NativeSocket.port(server));
			trace(s.connected);
			frames(1);
			if (server < 0) {
				trace(s.connected); // a web page: T_Socket.web.expected
				return;
			}
			var peer:int = accept(server);
			trace(s.connected, peer >= 0);
			s.writeInt(0x01020304);
			s.writeUTF("naïve");
			s.endian = Endian.LITTLE_ENDIAN;
			s.writeShort(0x0506);
			trace("pending", s.bytesPending);
			s.flush();
			trace("pending", s.bytesPending);
			var got:ByteArray = new ByteArray();
			var t0:int = getTimer();
			while (got.length < 14 && getTimer() < t0 + 5000)
				NativeSocket.receive(peer, got);
			trace(got.length, got.readInt() == 0x01020304, got.readUTF(), got.readUnsignedByte(), got.readUnsignedByte());

			var answer:ByteArray = new ByteArray();
			answer.endian = Endian.LITTLE_ENDIAN;
			answer.writeDouble(1.5);
			answer.writeUTFBytes("hello");
			NativeSocket.send(peer, answer, 0);
			while (s.bytesAvailable < 13 && getTimer() < t0 + 5000)
				stage.enterFrame();
			log = [];
			trace(s.bytesAvailable, s.readDouble(), s.readUTFBytes(3), s.bytesAvailable);
			error(function():void { s.readInt(); });

			// a lot, more than the machine takes at once
			var big:ByteArray = new ByteArray();
			big.length = 3000000;
			big[2999999] = 77;
			s.writeBytes(big);
			s.flush();
			got.clear();
			while (got.length < 3000000 && getTimer() < t0 + 20000) {
				NativeSocket.receive(peer, got);
				stage.enterFrame();
			}
			trace(got.length, got[2999999], s.bytesPending);

			// the other side closes: what is left can still be read
			NativeSocket.close(peer);
			frames(1);
			trace(s.connected, s.bytesAvailable, s.readUTFBytes(2));
			error(function():void { s.readByte(); });

			// nobody listens there any more
			var other:int = NativeSocket.listen(0), port:int = NativeSocket.port(other);
			NativeSocket.close(other);
			s.connect("127.0.0.1", port);
			frames(3);
		}

		private static function texts(server:int):void {
			var x:XMLSocket = new XMLSocket();
			for each (var type:String in [Event.CONNECT, Event.CLOSE, IOErrorEvent.IO_ERROR, DataEvent.DATA])
				x.addEventListener(type, hear);
			error(function():void { x.send("too early"); });
			x.connect("127.0.0.1", NativeSocket.port(server));
			frames(1);
			if (server < 0) {
				trace(x.connected);
				return;
			}
			var peer:int = accept(server);
			x.send("<hello to='you'/>");
			var got:ByteArray = new ByteArray();
			var t0:int = getTimer();
			while (got.length < 18 && getTimer() < t0 + 5000)
				NativeSocket.receive(peer, got);
			trace(got.length, got[got.length - 1], got.readUTFBytes(got.length - 1));
			var part:ByteArray = new ByteArray();
			part.writeUTFBytes("<a/>");
			part.writeByte(0);
			part.writeUTFBytes("<b>é");
			NativeSocket.send(peer, part, 0);
			frames(2);
			part.clear();
			part.writeUTFBytes("</b>");
			part.writeByte(0);
			NativeSocket.send(peer, part, 0);
			frames(2);
			x.close();
			trace(x.connected);
		}

		public static function run():void {
			var server:int = NativeSocket.listen(0);
			binary(server);
			texts(server);
			trace(SecureSocket.isSupported);
			error(function():void { new SecureSocket(); });
		}
	}
}
