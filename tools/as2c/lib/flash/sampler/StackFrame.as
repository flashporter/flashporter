package flash.sampler
{
	public final class StackFrame
	{
		public var name:String;
		public var file:String;
		public var line:uint;
		public var scriptID:Number;

		public function toString():String { return name + "()" + (file != null ? "[" + file + ":" + line + "]" : ""); }
	}
}
