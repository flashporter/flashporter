// Clipboard. ADAPTATION: the console has none that programs share: what the game puts there it gets back, until it ends
package flash.desktop
{
	public class Clipboard
	{
		private static var _general:Clipboard;

		private var _data:Object = {};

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
			return out;
		}

		public function clear():void
		{
			_data = {};
		}

		public function clearData(format:String):void
		{
			delete _data[format];
		}

		public function hasFormat(format:String):Boolean
		{
			return _data[format] != null;
		}

		public function getData(format:String, transferMode:String = "originalPreferred"):Object
		{
			return _data[format];
		}

		public function setData(format:String, data:Object, serializable:Boolean = true):Boolean
		{
			_data[format] = data;
			return true;
		}
	}
}
