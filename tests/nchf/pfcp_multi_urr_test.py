#!/usr/bin/env python3
import os, sys, time, struct, socket, subprocess, shutil

ROOT='/usr/local/src/xcloud-5gs'
W=sys.argv[1] if len(sys.argv)>1 else '/tmp/multi-urr'

def ie(t,v): return struct.pack('>HH',t,len(v))+v
def ie_u8(t,v): return ie(t,bytes([v&0xff]))
def ie_u16(t,v): return ie(t,struct.pack('>H',v))
def ie_u32(t,v): return ie(t,struct.pack('>I',v))
def ie_u64(t,v): return ie(t,struct.pack('>Q',v))
def parse_ies(data):
    out=[]; i=0
    while i+4<=len(data):
        t,l=struct.unpack('>HH',data[i:i+4]); i+=4
        if i+l>len(data): break
        out.append((t,data[i:i+l])); i+=l
    return out
def find_ie(ies,t):
    for it,v in ies:
        if it==t: return v
    return None
def build_msg(mtype,seid,seq,body,s=1):
    flags=0x20|(1 if s else 0)
    if s:
        return struct.pack('>BBHQI',flags,mtype,len(body)+12,seid,(seq&0xffffff)<<8)+body
    return struct.pack('>BBHI',flags,mtype,len(body)+4,(seq&0xffffff)<<8)+body
def parse_msg(data):
    flags=data[0]; mtype=data[1]; length=struct.unpack('>H',data[2:4])[0]
    if flags&1:
        seid=struct.unpack('>Q',data[4:12])[0]
        seq=struct.unpack('>I',data[12:16])[0]>>8
        body=data[16:4+length]
    else:
        seid=0; seq=struct.unpack('>I',data[4:8])[0]>>8; body=data[8:4+length]
    return {'flags':flags,'type':mtype,'seid':seid,'seq':seq,'ies':parse_ies(body),'body':body}

def make_urr(uid, quota, threshold):
    v=ie_u32(81,uid)+ie_u8(62,0x02)+ie(37,b'\x02\x81\x00')
    v+=ie(31,b'\x01'+struct.pack('>Q',threshold))
    v+=ie(73,b'\x01'+struct.pack('>Q',quota))
    return ie(6,v)
def make_pdr(pdr_id,teid,upf_ip,urr_ids,far_id=1):
    pdi=ie_u8(20,0)+ie_u8(160,0x0b)+ie(22,b'\x08internet')
    pdi+=ie(93,b'\x01'+socket.inet_aton('10.45.0.2'))
    pdi+=ie(21,b'\x01'+struct.pack('>I',teid)+socket.inet_aton(upf_ip))
    v=ie_u16(56,pdr_id)+ie_u32(29,100)+ie(2,pdi)+ie_u32(108,far_id)
    for u in urr_ids: v+=ie_u32(81,u)
    return ie(1,v)
def make_far(far_id=1):
    return ie(3,ie_u32(108,far_id)+ie_u16(44,0x0200)+ie(4,ie_u8(42,1)+ie_u8(160,0x11)))
def make_inner_ip(seq,size):
    src=socket.inet_aton('10.45.0.2'); dst=socket.inet_aton('10.45.0.1')
    plen=size-28
    udp=struct.pack('>HHHH',40000,9999,8+plen,0)
    payload=bytes([i&0xff for i in range(plen)])
    total=20+8+plen
    ip=bytearray(struct.pack('>BBHHHBBH4s4s',0x45,0,total,seq&0xffff,0,64,17,0,src,dst))
    def csum(d):
        if len(d)%2: d+=b'\x00'
        s=0
        for i in range(0,len(d),2): s+=(d[i]<<8)+d[i+1]
        while s>>16: s=(s&0xffff)+(s>>16)
        return (~s)&0xffff
    struct.pack_into('>H',ip,10,csum(ip))
    return bytes(ip)+udp+payload
def gtp_packet(teid,inner):
    return struct.pack('>BBHI',0x30,0xff,len(inner),teid)+inner

def parse_usage_report(v):
    ies=parse_ies(v)
    urr=find_ie(ies,81); seqn=find_ie(ies,104); vm=find_ie(ies,66)
    assert urr and len(urr)==4, 'usage report missing urr'
    out={'urr_id':struct.unpack('>I',urr)[0],'seqn':struct.unpack('>I',seqn)[0] if seqn else None,'total':0,'ul':0,'dl':0}
    if vm:
        flags=vm[0]; off=1
        if flags&0x01:
            out['total']=struct.unpack('>Q',vm[off:off+8])[0]; off+=8
        if flags&0x02:
            out['ul']=struct.unpack('>Q',vm[off:off+8])[0]; off+=8
        if flags&0x04:
            out['dl']=struct.unpack('>Q',vm[off:off+8])[0]; off+=8
    return out

def usage_reports_in(msg, ie_type):
    out=[]
    for t,v in msg['ies']:
        if t==ie_type:
            out.append(parse_usage_report(v))
    return out

class Session:
    def __init__(self, cp_ip, up_ip):
        self.cp_ip=cp_ip; self.up_ip=up_ip
        self.cp_seid=0x1111222233334444; self.up_seid=None; self.seq=1
        self.reports=[]; self.pending_msgs=[]
        self.sock=None
        self._open()
        self.observed={1:{},2:{}}
    def _open(self):
        if self.sock: self.sock.close()
        self.sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        self.sock.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
        self.sock.bind((self.cp_ip,8805)); self.sock.settimeout(2.0)
    def send(self,mtype,seid,body,s=1,seq=None):
        if seq is None: seq=self.seq; self.seq+=1
        self.sock.sendto(build_msg(mtype,seid,seq,body,s),(self.up_ip,8805))
        return seq
    def _recv_raw(self,timeout=1.0):
        end=time.time()+timeout
        while True:
            rem=end-time.time()
            if rem<=0:
                return None
            self.sock.settimeout(rem)
            try:
                data,_=self.sock.recvfrom(65535)
            except socket.timeout:
                return None
            m=parse_msg(data)
            if m['type']==1:
                self.send(2,0,ie(96,b'\x12\x34\x56\x78'),s=0,seq=m['seq'])
                continue
            return m
    def assoc_and_establish(self, urrs):
        self.send(5,0,ie(60,b'\x00'+socket.inet_aton(self.cp_ip))+ie(96,b'\x12\x34\x56\x78'),s=0)
        while True:
            m=self._recv_raw(2.0); assert m,'no assoc response'
            if m['type']==6: break
        body=ie(60,b'\x00'+socket.inet_aton(self.cp_ip))
        body+=ie(57,b'\x02'+struct.pack('>Q',self.cp_seid)+socket.inet_aton(self.cp_ip))
        body+=make_pdr(1,0x1234,self.up_ip,[u[0] for u in urrs],1)
        body+=make_far(1)
        body+=ie_u8(113,1)
        for u in urrs: body+=make_urr(*u)
        self.send(50,0,body,s=1)
        while True:
            m=self._recv_raw(2.0); assert m,'no establishment response'
            if m['type']==51: break
        assert find_ie(m['ies'],19)==b'\x01','establishment rejected'
        f=find_ie(m['ies'],57); assert f
        self.up_seid=struct.unpack('>Q',f[1:9])[0]
    def wait_for_type(self,mtype,timeout=2.0):
        for i,m in enumerate(self.pending_msgs):
            if m['type']==mtype:
                return self.pending_msgs.pop(i)
        end=time.time()+timeout
        while time.time()<end:
            m=self._recv_raw(max(0.05,end-time.time()))
            if not m: continue
            if m['type']==mtype: return m
            self.pending_msgs.append(m)
        return None
    def wait_report(self,timeout=2.5):
        m=self.wait_for_type(56,timeout)
        assert m is not None,'expected Session Report Request'
        reps=usage_reports_in(m,80)
        return {'msg':m,'seq':m['seq'],'reports':reps}
    def ack_report(self,rep,cause=1):
        self.send(57,self.up_seid,ie_u8(19,cause),s=1,seq=rep['seq'])
    def query_urr(self,urr_id,ref=None,timeout=2.0):
        body=ie(77,ie_u32(81,urr_id))
        if ref is not None: body+=ie(125,ref)
        seq=self.send(52,self.up_seid,body,s=1)
        while True:
            m=self.wait_for_type(53,timeout)
            assert m is not None,'no modification response'
            if m['seq']!=seq:
                self.pending_msgs.append(m); continue
            break
        assert find_ie(m['ies'],19)==b'\x01','query rejected'
        reps=usage_reports_in(m,78)
        for r in reps:
            assert r['urr_id']==urr_id,'query response URR mismatch %d != %d'%(r['urr_id'],urr_id)
        return reps
    def delete(self,timeout=2.0):
        seq=self.send(54,self.up_seid,b'',s=1)
        while True:
            m=self.wait_for_type(55,timeout)
            assert m is not None,'no deletion response'
            if m['seq']!=seq:
                self.pending_msgs.append(m); continue
            break
        assert find_ie(m['ies'],19)==b'\x01','deletion rejected'
        return usage_reports_in(m,79)
    def record(self,reps):
        for r in reps:
            d=self.observed[r['urr_id']]
            if r['seqn'] in d:
                assert d[r['seqn']]==r['total'], 'seqn %d urr %d value changed %d->%d'%(r['seqn'],r['urr_id'],d[r['seqn']],r['total'])
            else:
                d[r['seqn']]=r['total']
    def sum_observed(self,urr):
        return sum(self.observed[urr].values())

def start_upf(wdir):
    cfg=os.path.join(wdir,'vonr.yaml')
    shutil.copy(os.path.join(ROOT,'build/configs/vonr.yaml'),cfg)
    env=dict(os.environ)
    intro=subprocess.check_output(['python3','-c',"import json;print(json.load(open('/usr/local/src/xcloud-5gs/build/meson-info/intro-tests.json'))[4]['env']['LD_LIBRARY_PATH'])"],text=True).strip()
    env['LD_LIBRARY_PATH']=intro
    log=open(os.path.join(wdir,'upf.log'),'wb')
    p=subprocess.Popen([os.path.join(ROOT,'build/src/upf/upfd'),'-c',cfg,'-e','info'],stdout=log,stderr=subprocess.STDOUT,env=env)
    return p

def main():
    shutil.rmtree(W,ignore_errors=True); os.makedirs(W)
    os.system('ip link set lo up')
    os.system('ip tuntap add name ogstun mode tun 2>/dev/null')
    os.system('ip addr add 10.45.0.1/16 dev ogstun 2>/dev/null')
    os.system('ip link set ogstun up')
    p=start_upf(W); time.sleep(0.8)
    try:
        s=Session('127.0.0.4','127.0.0.7')
        s.assoc_and_establish([(1,1000000,28),(2,1000000,56)])
        print('ESTABLISHED up_seid=0x%x'%s.up_seid)
        gu=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
        total_bytes=0; pkt_n=0
        def send_pkt(size):
            nonlocal total_bytes,pkt_n
            gu.sendto(gtp_packet(0x1234,make_inner_ip(pkt_n,size)),('127.0.0.7',2152))
            pkt_n+=1; total_bytes+=size
            time.sleep(0.08)
            print('SENT pkt#%d size=%d total=%d'%(pkt_n,size,total_bytes))

        # 1: pkt1 28 -> Report A URR1 seq0=28
        send_pkt(28)
        A=s.wait_report(); s.record(A['reports'])
        assert A['reports']==[{'urr_id':1,'seqn':0,'total':28,'ul':28,'dl':0}], A
        print('REPORT_A',A['reports'])

        # 2: pkt2 28 -> Report C URR2 seq0=56 (U1 pending A)
        send_pkt(28)
        C=s.wait_report(); s.record(C['reports'])
        assert C['reports']==[{'urr_id':2,'seqn':0,'total':56,'ul':56,'dl':0}], C
        print('REPORT_C',C['reports'])

        # 3: Query URR1 ref R1 while A pending -> pending seq0=28 + delta seq1=28
        q1=s.query_urr(1,b'R1'); s.record(q1)
        assert [(r['seqn'],r['total']) for r in q1]==[(0,28),(1,28)], q1
        print('QUERY_U1_R1',q1)

        # pkt3 28 -> Report B URR1 seq2=28 pending; U2 pending C no new
        send_pkt(28)
        B=s.wait_report(); s.record(B['reports'])
        assert B['reports']==[{'urr_id':1,'seqn':2,'total':28,'ul':28,'dl':0}], B
        print('REPORT_B',B['reports'])

        # Deliver delayed ACK for A (seqn0) while B(U1 seq2) and C(U2 seq0) pending
        s.ack_report(A)
        time.sleep(0.05)

        # Query URR2 R2: must still see pending C seq0=56 + delta seq1=28
        q2=s.query_urr(2,b'R2'); s.record(q2)
        assert [(r['seqn'],r['total']) for r in q2]==[(0,56),(1,28)], q2
        print('QUERY_U2_R2',q2)

        # Query URR1 R3: B still pending seq2=28 (delayed ACK A did not commit B)
        q3=s.query_urr(1,b'R3'); s.record(q3)
        assert [(r['seqn'],r['total']) for r in q3]==[(2,28)], q3
        print('QUERY_U1_R3',q3)

        # pkt4 size56 -> Reports E(U1 seq3=56) and F(U2 seq2=56)
        send_pkt(56)
        r1=s.wait_report(); r2=s.wait_report()
        reps={r['reports'][0]['urr_id']:r for r in (r1,r2)}
        assert 1 in reps and 2 in reps, (r1,r2)
        E=reps[1]; F=reps[2]
        s.record(E['reports']); s.record(F['reports'])
        assert E['reports']==[{'urr_id':1,'seqn':3,'total':56,'ul':56,'dl':0}], E
        assert F['reports']==[{'urr_id':2,'seqn':2,'total':56,'ul':56,'dl':0}], F
        print('REPORT_E',E['reports'],'REPORT_F',F['reports'])

        # Query URR1 no-ref #1: pending E seq3=56 cached
        qn1=s.query_urr(1,None); s.record(qn1)
        assert [(r['seqn'],r['total']) for r in qn1]==[(3,56)], qn1
        print('QUERY_U1_NOREF1',qn1)

        # pkt5 28 -> Report G URR1 seq4=28 (U2 pending F)
        send_pkt(28)
        G=s.wait_report(); s.record(G['reports'])
        assert G['reports']==[{'urr_id':1,'seqn':4,'total':28,'ul':28,'dl':0}], G
        print('REPORT_G',G['reports'])

        # Query URR1 no-ref #2: fresh pending G, not cached old E
        qn2=s.query_urr(1,None); s.record(qn2)
        assert [(r['seqn'],r['total']) for r in qn2]==[(4,28)], qn2
        print('QUERY_U1_NOREF2',qn2)

        # Query URR2 with ref R1 (same ref text as used for URR1) must be URR2-scoped
        q2r1=s.query_urr(2,b'R1'); s.record(q2r1)
        assert [(r['seqn'],r['total']) for r in q2r1]==[(2,56),(3,28)], q2r1
        print('QUERY_U2_R1',q2r1)

        # Replay duplicate/old acks: A, C; must not alter cleared state
        s.ack_report(A); s.ack_report(C); time.sleep(0.05)

        # pkt6 28 -> Report H U1 seq5=28 pending; U2 no trigger
        send_pkt(28)
        H=s.wait_report(); s.record(H['reports'])
        assert H['reports']==[{'urr_id':1,'seqn':5,'total':28,'ul':28,'dl':0}], H
        print('REPORT_H',H['reports'])

        # Crash/restart CP fixture: close socket, rebind same CP identity; pending H survives
        s._open()
        time.sleep(0.2)
        # replay old ACK H to ensure duplicate ack handling (H still pending before query)
        qr=s.query_urr(1,b'R5'); s.record(qr)
        assert [(r['seqn'],r['total']) for r in qr]==[(5,28)], qr
        print('QUERY_AFTER_CP_RESTART_R5',qr)
        # duplicate ACK of H after Query cleared pending must not change anything
        s.ack_report(H); time.sleep(0.05)
        # Query with R6 should show zero delta / no pending
        q6=s.query_urr(1,b'R6'); s.record(q6)
        assert all(r['total']==0 for r in q6), q6
        print('QUERY_U1_R6_ZERO',q6)

        # pkt7 28 -> Report I U1 (seq?) and J U2 (threshold 56 since last_report168) both
        send_pkt(28)
        ri=s.wait_report(); rj=s.wait_report()
        reps={r['reports'][0]['urr_id']:r for r in (ri,rj)}
        assert 1 in reps and 2 in reps,(ri,rj)
        I=reps[1]; J=reps[2]
        s.record(I['reports']); s.record(J['reports'])
        assert I['reports'][0]['total']==28 and I['reports'][0]['urr_id']==1, I
        assert J['reports'][0]['total']==56 and J['reports'][0]['urr_id']==2, J
        print('REPORT_I',I['reports'],'REPORT_J',J['reports'])
        s.ack_report(I); s.ack_report(J); time.sleep(0.05)

        # Final deletion response usage + conservation per URR
        dele=s.delete(); s.record(dele)
        print('DELETE_REPORTS',dele)
        for urr in (1,2):
            got=s.sum_observed(urr)
            print('CONSERVE urr=%d unique_seqn_sum=%d injected=%d seqns=%s'%(urr,got,total_bytes,sorted(s.observed[urr].items())))
            assert got==total_bytes,'URR%d usage mismatch %d != %d'%(urr,got,total_bytes)
        print('MULTI_URR_TEST_PASS total_injected=%d'%total_bytes)
    finally:
        p.terminate()
        try: p.wait(timeout=3)
        except: p.kill()

if __name__=='__main__':
    main()