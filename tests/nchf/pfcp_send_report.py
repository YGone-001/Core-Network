#!/usr/bin/env python3
import sys, socket, struct, time, os

def ie(t,v): return struct.pack('>HH',t,len(v))+v
def ie_u32(t,v): return ie(t,struct.pack('>I',v))
def ie_u64(t,v): return ie(t,struct.pack('>Q',v))
def parse_ies(data):
    out=[]; i=0
    while i+4<=len(data):
        t,l=struct.unpack('>HH',data[i:i+4]); i+=4
        if i+l>len(data): break
        out.append((t,data[i:i+l])); i+=l
    return out
def build_msg(mtype,seid,seq,body,s=1):
    flags=0x20|(1 if s else 0)
    if s:
        return struct.pack('>BBHQI',flags,mtype,len(body)+12,seid,(seq&0xffffff)<<8)+body
    return struct.pack('>BBHI',flags,mtype,len(body)+4,(seq&0xffffff)<<8)+body

def parse_spec(spec):
    d={}
    for part in spec.split(','):
        if not part: continue
        k,v=part.split('=')
        d[k]=int(v,0)
    return d

def main():
    if len(sys.argv)<7:
        print('usage: pfcp_send_report.py smf_ip cp_src_ip cp_seid urr_id ur_seq spec')
        return 2
    smf_ip=sys.argv[1]; src_ip=sys.argv[2]
    cp_seid=int(sys.argv[3],0); urr_id=int(sys.argv[4],0); ur_seq=int(sys.argv[5],0)
    spec=parse_spec(sys.argv[6])
    total=spec.get('total'); ul=spec.get('ul'); dl=spec.get('dl')
    flags=0; vm=b''
    # PFCP Volume Measurement flags at octet5 (wire bit order from Open5GS parser):
    # tovol=0x01, ulvol=0x02, dlvol=0x04
    if total is not None:
        flags|=0x01
    if ul is not None:
        flags|=0x02
    if dl is not None:
        flags|=0x04
    vm+=bytes([flags])
    if total is not None: vm+=struct.pack('>Q',total)
    if ul is not None: vm+=struct.pack('>Q',ul)
    if dl is not None: vm+=struct.pack('>Q',dl)
    ur=ie_u32(81,urr_id)+ie_u32(104,ur_seq)+ie(63,b'\x01\x00\x00')+ie(66,vm)
    body=ie(39,b'\x02')+ie(80,ur)
    sock=socket.socket(socket.AF_INET,socket.SOCK_DGRAM)
    sock.setsockopt(socket.SOL_SOCKET,socket.SO_REUSEADDR,1)
    sock.bind((src_ip,8805))
    sock.settimeout(0.5)
    seq=1
    pkt=build_msg(56,cp_seid,seq,body,1)
    print('SENDING len=%d cp_seid=0x%x urr=%d seqn=%d spec=%s'%(len(pkt),cp_seid,urr_id,ur_seq,spec))
    sock.sendto(pkt,(smf_ip,8805))
    end=time.time()+3.0
    got=None
    while time.time()<end:
        try:
            data,addr=sock.recvfrom(65535)
        except socket.timeout:
            continue
        flags_b=data[0]; mt=data[1]; length=struct.unpack('>H',data[2:4])[0]
        if flags_b&1:
            seid=struct.unpack('>Q',data[4:12])[0]; rseq=struct.unpack('>I',data[12:16])[0]>>8; b=data[16:4+length]
        else:
            seid=0; rseq=struct.unpack('>I',data[4:8])[0]>>8; b=data[8:4+length]
        ies=parse_ies(b)
        if mt==1:
            # heartbeat request -> respond
            resp=build_msg(2,0,rseq,ie(96,b'\x12\x34\x56\x78'),0)
            sock.sendto(resp,(smf_ip,8805))
            continue
        print('RECV type=%d seid=0x%x seq=%d ies=%s'%(mt,seid,rseq,[(t,v.hex()) for t,v in ies]))
        if mt==57:
            cause=[v for t,v in ies if t==19]
            got=cause[0][0] if cause else None
            print('REPORT_RESPONSE cause=%s'%got)
            break
    # keep socket briefly to answer heartbeat requests during SMF processing
    end2=time.time()+0.8
    while time.time()<end2:
        try:
            data,addr=sock.recvfrom(65535)
        except socket.timeout:
            continue
        if len(data)>1 and data[1]==1 and (data[0]&1)==0:
            rseq=struct.unpack('>I',data[4:8])[0]>>8
            resp=build_msg(2,0,rseq,ie(96,b'\x12\x34\x56\x78'),0)
            sock.sendto(resp,(smf_ip,8805))
    return 0 if got==1 else 1

if __name__=='__main__':
    sys.exit(main())
