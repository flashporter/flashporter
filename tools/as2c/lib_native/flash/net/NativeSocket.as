// Declarations only (tools/as2c/lib_native): the machine's TCP sockets (flash/net_socket.c), a number each.
package flash.net
{
	import flash.utils.ByteArray;

	public class NativeSocket
	{
		// a connection being made, -1: it cannot be
		public static function open(host:String, port:int):int { return -1; }
		// 0 being made, 1 connected, 2 the other side closed it, 3 it failed
		public static function state(id:int):int { return 3; }
		// what has come is put at the end of `into`: how much
		public static function receive(id:int, into:ByteArray):int { return 0; }
		// the bytes of `from` from `at` on: how many were taken, -1: the connection is gone
		public static function send(id:int, from:ByteArray, at:uint):int { return -1; }
		public static function close(id:int):void {}
		// the other end, for the tests: a socket that waits for connections from this machine, one that came in (-1: none), its port
		public static function listen(port:int):int { return -1; }
		public static function accept(id:int):int { return -1; }
		public static function port(id:int):int { return 0; }
	}
}
