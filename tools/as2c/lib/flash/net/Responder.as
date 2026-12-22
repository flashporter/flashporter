// flash.net.Responder: the two functions a call's answer goes to
package flash.net
{
	public class Responder
	{
		private var _result:Function;
		private var _status:Function;

		public function Responder(result:Function, status:Function = null)
		{
			_result = result;
			_status = status;
		}

		// (not Flash's: NetConnection.call) the call failed
		public function failed(info:Object):void
		{
			if (_status != null)
				_status(info);
		}
	}
}
