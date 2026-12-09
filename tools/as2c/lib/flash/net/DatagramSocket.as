// flash.net.DatagramSocket: the console has no network; a socket is made, is never bound and sends
// nothing (as AIR without a network). ADAPTATION: no events and no IOError.
package flash.net
{
	import flash.events.EventDispatcher;

	public class DatagramSocket extends EventDispatcher
	{
		public function DatagramSocket()
		{
			super();
		}

		public function bind(localPort:int = 0, localAddress:String = null):void {}
		public function connect(remoteAddress:String, remotePort:int):void {}
		public function send(bytes:Object, ...args):void {}
		public function close():void {}

		public function get localPort():int
		{
			return 0;
		}
	}
}
