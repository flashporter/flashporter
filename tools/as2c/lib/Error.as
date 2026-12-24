// The AS3 top-level Error, written in AS3 and translated like the game's code (tools/as2c/lib:
// the library part of the language that needs no C). ax3 maps it onto Haxe's flash.errors.Error;
// as3-js onto JS's Error. Behaviour from the AVM2 / Flash Player documentation:
// toString() is "<name>: <message>", or "<name>" when the message is empty.
package
{
	public dynamic class Error
	{
		public var message:String;
		public var name:String = "Error";
		private var _errorID:int;

		public function Error(message:String = "", id:int = 0)
		{
			this.message = message;
			_errorID = id;
		}

		public function get errorID():int
		{
			return _errorID;
		}

		public function getStackTrace():String
		{
			// ADAPTATION: the program keeps no list of the calls: the first line alone. Flash Player 11.5 and later give a text to
			// every program, before that only the debug player did (null was here: err.getStackTrace().split("\n") ended in #1009)
			return toString();
		}

		public function toString():String
		{
			return message ? name + ": " + message : name;
		}
	}
}
