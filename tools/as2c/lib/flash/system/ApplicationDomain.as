// flash.system.ApplicationDomain: one program, one domain; definitions are the program's classes.
package flash.system
{
	import flash.utils.ByteArray;
	import flash.utils.getDefinitionByName;

	public final class ApplicationDomain
	{
		private static var _current:ApplicationDomain;
		public var parentDomain:ApplicationDomain;

		public function ApplicationDomain(parentDomain:ApplicationDomain = null)
		{
			this.parentDomain = parentDomain;
		}

		public static function get currentDomain():ApplicationDomain
		{
			if (_current == null)
				_current = new ApplicationDomain();
			return _current;
		}

		public function getDefinition(name:String):Object
		{
			return getDefinitionByName(name);
		}

		public function hasDefinition(name:String):Boolean
		{
			try {
				return getDefinitionByName(name) != null;
			} catch (e:Error) {
			}
			return false;
		}

		public function getQualifiedDefinitionNames():Vector.<String>
		{
			var out:Vector.<String> = new Vector.<String>();
			var names:Array = NativeClasses.names();
			for (var i:int = 0; names != null && i < names.length; i++)
				out.push(names[i]);
			return out;
		}

		public static const MIN_DOMAIN_MEMORY_LENGTH:uint = 1024;
		private var _domainMemory:ByteArray;

		public function get domainMemory():ByteArray { return _domainMemory; }

		// the operators of avm2.intrinsics.memory work on it
		public function set domainMemory(value:ByteArray):void
		{
			_domainMemory = value;
			if (this == _current)
				NativeMemory.use(value);
		}
	}
}
