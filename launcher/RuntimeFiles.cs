using System.Globalization;
using System.Security.Cryptography;
using System.Reflection.PortableExecutable;
using System.Reflection.Metadata;

namespace GFL2.Launcher;
internal static class RuntimeFiles
{
    public const string SupportedHash = "CB823D7E372BA2741B2732C3E865C076EEF43B0BEC63474BC150862E8D00C7E9";
    public static string Home => AppContext.BaseDirectory;
    public static string RuntimePath => Path.Combine(Home, "GFL2.LoungePose.dll");
    public static bool IsAdministrator
    {
        get{using var identity=System.Security.Principal.WindowsIdentity.GetCurrent();return new System.Security.Principal.WindowsPrincipal(identity).IsInRole(System.Security.Principal.WindowsBuiltInRole.Administrator);}
    }
    public static void CheckGame(string exe)
    {
        if (!File.Exists(exe) || !Path.GetFileName(exe).Equals("GF2_Exilium.exe", StringComparison.OrdinalIgnoreCase))
            throw new InvalidOperationException("請選擇 GF2_Exilium.exe。");
        string assembly = Path.Combine(Path.GetDirectoryName(exe)!, "GameAssembly.dll");
        using var stream = File.OpenRead(assembly);
        using var sha = SHA256.Create();
        string hash = Convert.ToHexString(sha.ComputeHash(stream));
        if (hash != SupportedHash) throw new InvalidOperationException("這個 GameAssembly.dll 尚未適配。遊戲更新後需重新核對介面，這次不載入模組。\nSHA256: " + hash);
        if (!File.Exists(RuntimePath)) throw new FileNotFoundException("找不到模組 DLL，請保留完整發行目錄。", RuntimePath);
        if (!File.Exists(Path.Combine(Home, "GFL2.AnimationImport.exe"))) throw new FileNotFoundException("找不到 GFL2.AnimationImport.exe，請保留完整發行目錄。");
        GetStartRva();
    }
    static void CheckManagedContract()
    {
        using var stream=File.OpenRead(Path.Combine(Home,"GFL2.Pose.Managed.dll"));using var pe=new PEReader(stream);var metadata=pe.GetMetadataReader();
        bool start=false,late=false;
        foreach(var handle in metadata.TypeDefinitions)
        {
            var type=metadata.GetTypeDefinition(handle);if(metadata.GetString(type.Namespace)!="GFL2.Pose")continue;string name=metadata.GetString(type.Name);
            foreach(var methodHandle in type.GetMethods())
            {
                var method=metadata.GetMethodDefinition(methodHandle);string methodName=metadata.GetString(method.Name),signature=Convert.ToHexString(metadata.GetBlobBytes(method.Signature));
                if((method.Attributes&System.Reflection.MethodAttributes.PinvokeImpl)!=0)throw new InvalidOperationException("Unity 更新元件不應宣告新的 P/Invoke。");
                if(name=="Entry"&&methodName=="Start"&&signature=="000001")start=true;
                if(name=="Driver"&&methodName=="LateUpdate"&&signature=="200001")late=true;
            }
        }
        foreach(var handle in metadata.AssemblyReferences)
        {
            string name=metadata.GetString(metadata.GetAssemblyReference(handle).Name);
            if(name!="mscorlib"&&name!="System"&&name!="System.Core"&&name!="UnityEngine.CoreModule"&&name!="UnityEngine.AnimationModule")throw new InvalidOperationException("Unity 更新元件包含不相容參考："+name);
        }
        if(!start||!late)throw new InvalidOperationException("Unity 更新元件入口或 LateUpdate 簽名不符。");
    }
    public static int GetStartRva()
    {
        using var stream=File.OpenRead(RuntimePath);using var pe=new PEReader(stream);
        var dir=pe.PEHeaders.PEHeader?.ExportTableDirectory??default;
        if(dir.RelativeVirtualAddress==0)throw new InvalidOperationException("模組缺少初始化匯出，請保留完整的 0.3 版本檔案。");
        var table=pe.GetSectionData(dir.RelativeVirtualAddress).GetReader();table.Offset=24;int count=table.ReadInt32();int funcs=table.ReadInt32(),names=table.ReadInt32(),ordinals=table.ReadInt32();
        if(count<1||count>10000)throw new InvalidOperationException("模組匯出表無效。");
        var nr=pe.GetSectionData(names).GetReader();var or=pe.GetSectionData(ordinals).GetReader();
        for(int i=0;i<count;i++)
        {
            int nameRva=nr.ReadInt32();int ordinal=or.ReadUInt16();var chars=pe.GetSectionData(nameRva).GetReader();var bytes=new List<byte>();
            for(int j=0;j<256;j++){byte c=chars.ReadByte();if(c==0)break;bytes.Add(c);}
            if(System.Text.Encoding.ASCII.GetString(bytes.ToArray())!="GF2_Start")continue;
            var function=pe.GetSectionData(funcs+ordinal*4).GetReader();int rva=function.ReadInt32();
            if(!pe.PEHeaders.SectionHeaders.Any(s=>(s.SectionCharacteristics&SectionCharacteristics.MemExecute)!=0&&rva>=s.VirtualAddress&&rva<s.VirtualAddress+Math.Max(s.VirtualSize,s.SizeOfRawData)))throw new InvalidOperationException("模組初始化入口無效。");
            return rva;
        }
        throw new InvalidOperationException("模組版本不符，請使用同一個 0.3 資料夾內的檔案。");
    }
    public static void Log(string text)
    {
        try{File.AppendAllText(Path.Combine(Home,"launcher.log"),DateTimeOffset.Now.ToString("O")+" "+text+Environment.NewLine);}catch(IOException){}
    }
    public static void Command(bool enabled, int target, int side, float strength, int scan)
    {
        string text = $"enabled={(enabled ? 1 : 0)}\ntarget={target}\nside={side}\nstrength={strength.ToString(CultureInfo.InvariantCulture)}\nscan={scan}\n";
        string path=Path.Combine(Home,"command.ini"), temp=path+".tmp";
        File.WriteAllText(temp,text,new System.Text.UTF8Encoding(false));File.Move(temp,path,true);
    }
    public static Dictionary<string,string> Status()
    {
        var result=new Dictionary<string,string>();string file=Path.Combine(Home,"status.ini");
        if(!File.Exists(file))return result;
        foreach(string line in File.ReadAllLines(file)){int p=line.IndexOf('=');if(p>0)result[line[..p]]=line[(p+1)..];}
        return result;
    }
}
