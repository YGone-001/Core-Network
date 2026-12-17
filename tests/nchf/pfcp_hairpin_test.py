#!/usr/bin/env python3
import os,sys,time,struct,socket,subprocess,shutil
ROOT='/usr/local/src/xcloud-5gs'
W=sys.argv[1] if len(sys.argv)>1 else '/tmp/hairpin'

def ie(t,v): return struct.pack('>HH',t,len(v))+v
def ie_u8(t,v): return ie(t,bytes([v&0xff]))
def ie_u16(t,v): return ie(t,struct.pack('>H',v))
def ie_u32(t,v): return ie(t,struct.pack('>I',v))
def ie_u64(t,v): return ie(t,struct.pack('>Q',v))
def parse_ies(d):
    out=[]; i=0
    while i+4<=len(d):
        t,l=struct.unpack('>HH',d[i:i+4]); i+=4
        if i+l>len(d): break
        out.append((t,d[i:i+l])); i+=l
    return out
def find_ie(ies,t):
    for it,v in ies:
        if it==t: return v
    return None
def buid_msg(mtype,seid,seq,body,s=1):
    flags=0x20|(1 if s else 0)
    if s: return struct.pack('>BBHQI',flags,mtype,len(body)+12,seid,(seq&0xffffff)<<8)+body
    return struct.pack('>BBHI',flags,mtype,len(body)+4,(seq&0xffffff)<<8)+body
def parse_msg(d):
    flags=d[0]; t=d[1]; l=struct.unpack('>H',d[2:4])[0]
    if flags&1:
        seid=struct.unpack('>Q',d[4:12])[0]; seq=struct.unpack('>I',d[12:16])[0]>>8; b=d[16:4+l]
    else:
        seid=0; seq=struct.unpack('>I',d[4:8])[0]>>8; b=d[8:4+l]
    return {'type':t,'seid':seid,'seq':seq,'ies':parse_ies(b)}
def make_urr(uid,quota,threshold):
    v=ie_u32(81,uid)+ie_u8(62,0x02)+ie(37,b'\x02\x81\x00')+ie(31,b'\x01'+struct.pack('>Q',threshold))+ie(73,b'\x01'+struct.pack('>Q',quota))
    return ie(6,v)
def make_ul_pdr(teid,upf_ip,ue_ip,urrid,farid=1):
    pdi=ie_u8(20,0)+ie_u8(160,0x0b)+ie(22,b'\x08internet')+ie(93,b'\x01'+socket.inet_aton(ue_ip))
    pdi+=ie(21,b'\x01'+struct.pack('>I',teid)+socket.inet_aton(upf_ip))
    v=ie_u16(56,1)+ie_u32(29,100)+ie(2,pdi)+ie_u32(108,farid)+ie_u32(81,urrid)
    return ie(1,v)
def make_core_pdr(ue_ip,urrid,farid):
    pdi=ie_u8(20,1)+ie_u8(160,0x11)+ie(22,b'\x08internet')+ie(93,b'\x01'+socket.inet_aton(ue_ip))
    v=ie_u16(56,1)+ie_u32(29,100)+ie(2,pdi)+ie_u32(108,farid)+ie_u32(81,urrid)
    return ie(1,v)
def make_far_core(farid=1):
    return ie(3,ie_u32(108,farid)+ie_u16(44,0x0200)+ie(4,ie_u8(42,1)+ie_u8(160,0x11)))
def make_far_access(farid,teid,remote_ip):
    ohc=b'\x01\x00'+struct.pack('>I',teid)+socket.inet_aton(remote_ip)
    fwd=ie_u8(42,0)+ie(84,ohc)
    return ie(3,ie_u32(108,farid)+ie_u16(44,0x0200)+ie(4,fwd))
def inner_ip(src,dst,size,seq=0):
    plen=size-28; udp=struct.pack('>HHHH',40000,9999,8+plen,0); payload=bytes([i&0xff for i in range(plen)])
    total=20+8+plen
    ip=bytearray(struct.pack('>BBHHHBBH4s4s',0x45,0,total,seq,0,64,17,0,socket.inet_aton(src),socket.inet_aton(dst)))
    def csum(d):
        if len(d)%2: d+=b'\x00'
        s=0
        for i in range(0,len(d),2): s+=(d[i]<<8)+d[i+1]
        while s>>16: s=(s&0xffff)+(s>>16)
        return (~s)&0xffff
    struct.pack_into('>H',ip,10,csum(ip))
    return bytes(ip)+udp+payload
def gtp(teid,inner):
    return struct.pack('>BBHI',0x30,0xff,len(inner),teid)+inner

def start_upf(wdir):
    shutil.copy(os.path.join(ROOT,'build/configs/vonr.yaml'),os.path.join(wdir,'vonr.yaml'))
    intro=subprocess.check_output(['python3','-c',"import json;print(json.load(open('/usr/local/src/xcloud-5gs/build/meson-info/intro-tests.json'))[4]['env']['LD_LIBRARY_PATH'])"],text=True).strip()
    env=dict(os.environ); env['LD_LIBRARY_PATH']=intro
    log=open(os.path.join(wdir,'upf.log'),'wb')
    return subprocess.Popen([os.path.join(ROOT,'build/src/upf/upfd'),'-c',os.path.join(wdir,'vonr.yaml'),'-e','info'],stdout=log,stderr=subprocess.STDOUT,env=env)

class CP:
    def __init__(self,up_ip='127.0.0.7'):
        self.up_ip=up_ip; self.seq=1
        self.sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
        self.sock.bind(('127.0.0.4',8805)); self.sock.settimeout(1.0)
    def send(self,t,seid,body,s=1,seq=None):
        if seq is None: seq=self.seq; self.seq+=1
        self.sock.sendto(buid_msg(t,seid,seq,body,s),(self.up_ip,8805))
        return seq
    def recv(self,timeout=1.0):
        self.sock.settimeout(timeout)
        try: d,_=self.sock.recvfrom(65535)
        except socket.timeout: return None
        m=parse_msg(d)
        if m['type']==1:
            self.send(2,0,ie(96,b'\x12\x34\x56\x78'),0,seq=m['seq']); return None
        return m
    def wait_type(self,t,timeout=2.0):
        end=time.time()+timeout
        while time.time()<end:
            m=self.recv(max(0.05,end-time.time()))
            if m and m['type']==t: return m
        return None
    def establish(self,cp_seid,body_pdrs):
        fseid=b'\x02'+struct.pack('>Q',cp_seid)+socket.inet_aton('127.0.0.4')
        body=ie(60,b'\x00'+socket.inet_aton('127.0.0.4'))+ie(57,fseid)+ie_u8(113,1)+body_pdrs
        self.send(50,0,body,1)
        m=self.wait_type(51,2.0); assert m,'no est'
        assert find_ie(m['ies'],19)==b'\x01','est rejected'
        f=find_ie(m['ies'],57); up=struct.unpack('>Q',f[1:9])[0]
        print('ESTAB cp=0x%x up=0x%x'%(cp_seid,up))
        return up

def main():
    shutil.rmtree(W,ignore_errors=True); os.makedirs(W)
    os.system('ip link set lo up')
    os.system('ip tuntap add name ogstun mode tun 2>/dev/null')
    os.system('ip addr add 10.45.0.1/16 dev ogstun 2>/dev/null')
    os.system('ip link set ogstun up')
    p=start_upf(W); time.sleep(0.8)
    try:
        cp=CP('127.0.0.7')
        cp.send(5,0,ie(60,b'\x00'+socket.inet_aton('127.0.0.4'))+ie(96,b'\x12\x34\x56\x78'),0)
        assert cp.wait_type(6,2.0),'no assoc'
        # Session A UE1 10.45.0.2: UL PDR -> CORE, URR quota huge (no report)
        bodyA=make_ul_pdr(0x1111,'127.0.0.7','10.45.0.2',1,1)+make_far_core(1)+make_urr(1,1000000,1000000)
        upA=cp.establish(0xAAAAAAAAAAAAAAAA,bodyA)
        # Session B UE2 10.45.0.3: DL/CORE PDR -> ACCESS with outer GTP-U to 127.0.0.9 TEID 0x2222, URR quota 28
        bodyB=make_core_pdr('10.45.0.3',1,2)+make_far_access(2,0x2222,'127.0.0.9')+make_urr(1,32,28)
        upB=cp.establish(0xBBBBBBBBBBBBBBBB,bodyB)
        # receiver for hairpinned DL
        rx=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        rx.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
        rx.bind(('127.0.0.9',2152)); rx.settimeout(0.8)
        gu=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        for i in range(2):
            gu.sendto(gtp(0x1111,inner_ip('10.45.0.2','10.45.0.3',28,i)),('127.0.0.7',2152))
            time.sleep(0.15)
        received=[]
        for i in range(3):
            try:
                d,a=rx.recvfrom(2048); received.append((a,len(d),d[1],struct.unpack('>I',d[4:8])[0]))
            except socket.timeout: break
        print('HAIRPIN_RX',received)
        # expect exactly 1 forwarded hairpin packet (28 inner bytes, TEID 0x2222)
        assert len(received)==1,'expected 1 forwarded hairpin packet, got %d'%len(received)
        assert received[0][2]==0xff and received[0][3]==0x2222
        # receive report for session B URR (threshold/quota 28)
        rep=cp.wait_type(56,1.5)
        assert rep,'expected session B usage report'
        ur=find_ie(rep['ies'],80); assert ur
        ies=parse_ies(ur)
        vm=find_ie(ies,66)
        assert vm and vm[0]&0x01
        total=struct.unpack('>Q',vm[1:9])[0]
        print('HAIRPIN_REPORT total=%d'%total)
        assert total==28,'hairpin report total %d !=28'%total
        # ack report
        cp.send(57,upB,ie_u8(19,1),1,seq=rep['seq'])
        print('HAIRPIN_TEST_PASS forwarded=1 blocked=1')
    finally:
        p.terminate()
        try: p.wait(timeout=3)
        except: p.kill()

if __name__=='__main__': main()