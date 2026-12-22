package flash.system
{
	public class LoaderContext
	{
		public var checkPolicyFile:Boolean;
		public var applicationDomain:ApplicationDomain;
		public var securityDomain:SecurityDomain;
		public var allowCodeImport:Boolean = true;
		public var parameters:Object;
		public var requestedContentParent:Object;
		public var imageDecodingPolicy:String = ImageDecodingPolicy.ON_DEMAND;

		public function LoaderContext(checkPolicyFile:Boolean = false, applicationDomain:ApplicationDomain = null, securityDomain:SecurityDomain = null)
		{
			this.checkPolicyFile = checkPolicyFile;
			this.applicationDomain = applicationDomain;
			this.securityDomain = securityDomain;
		}

		// the older name of allowCodeImport: one switch
		public function get allowLoadBytesCodeExecution():Boolean { return allowCodeImport; }
		public function set allowLoadBytesCodeExecution(value:Boolean):void { allowCodeImport = value; }
	}
}
