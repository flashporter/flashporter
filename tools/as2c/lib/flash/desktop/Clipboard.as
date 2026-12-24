// Clipboard. ADAPTATION: the console has none that programs share: what the game puts there it gets back, until it ends
package flash.desktop
{
	public class Clipboard
	{
		private static var _general:Clipboard;

		private var _data:Object = {};
		private var _handlers:Object = {}; // by format: the function that makes the data when it is first asked for

		public static function get generalClipboard():Clipboard
		{
			if (_general == null)
				_general = new Clipboard();
			return _general;
		}

		public function get formats():Array
		{
			var out:Array = [];
			for (var f:String in _data)
				out.push(f);
			for (var h:String in _handlers)
				if (_data[h] == null)
					out.push(h);
			return out;
		}

		public function clear():void
		{
			_data = {};
			_handlers = {};
		}

		public function clearData(format:String):void
		{
			delete _data[format];
			delete _handlers[format];
		}

		public function hasFormat(format:String):Boolean
		{
			return _data[format] != null || _handlers[format] != null;
		}

		public function getData(format:String, transferMode:String = "originalPreferred"):Object
		{
			if (_data[format] == null && _handlers[format] != null) {
				var make:Function = _handlers[format];
				_data[format] = make();
				delete _handlers[format];
			}
			return _data[format];
		}

		public function setData(format:String, data:Object, serializable:Boolean = true):Boolean
		{
			_data[format] = data;
			delete _handlers[format];
			return true;
		}

		public function setDataHandler(format:String, handler:Function, serializable:Boolean = true):Boolean
		{
			delete _data[format];
			_handlers[format] = handler;
			return true;
		}
	}
}
