// flash.net.SecureSocket (AIR): a Socket over TLS.
// ADAPTATION: not supported here, as AIR says of a machine without it: isSupported is false and making one throws. The console's
// own service (ssl:C) has no TLS version that today's servers take, and no TLS library is built in.
package flash.net
{
	import flash.errors.IllegalOperationError;
	import flash.utils.ByteArray;

	public class SecureSocket extends Socket
	{
		public static function get isSupported():Boolean { return false; }

		public function SecureSocket()
		{
			super();
			throw new IllegalOperationError("Error #2014: Feature is not available at this time.", 2014);
		}

		public function get serverCertificateStatus():String { return "unknown"; }
		public function get serverCertificate():* { return null; }
		public function addBinaryChainBuildingCertificate(certificate:ByteArray, trusted:Boolean):void {}
	}
}
