// flash.net.NetStream (2026-12-23): the class was missing, and a game with an intro film did not translate. The film is not played: the
// game hears that it was not found and goes on.
package {
	import flash.display.Stage;
	import flash.events.NetStatusEvent;
	import flash.media.Video;
	import flash.net.NetConnection;
	import flash.net.NetStream;
	import flash.utils.getTimer;

	public class T_NetStream {
		public static function run():void {
			var stage:Stage = new Stage();
			var c:NetConnection = new NetConnection();
			try {
				new NetStream(c);
			} catch (e:ArgumentError) {
				trace(e.errorID);
			}
			c.connect(null);
			var s:NetStream = new NetStream(c);
			s.client = {onMetaData: function(info:Object):void { trace("no film, no data"); }};
			var v:Video = new Video();
			v.attachNetStream(s);
			stage.addChild(v);
			s.addEventListener(NetStatusEvent.NET_STATUS, function(e:NetStatusEvent):void { trace(e.info.level, e.info.code, e.info.details); });
			s.play("intro.flv");
			trace("asked", s.time, s.bufferLength);
			var t0:int = getTimer();
			while (getTimer() < t0 + 3) {}
			stage.enterFrame();
			s.play(null);
			s.close();
			trace(v.videoWidth);
		}
	}
}
