'use strict';
// Test-only ICE candidate relay. Restrict destinations and senders to this host.
// The encrypted DTLS/SRTP payload is forwarded unchanged; only RTP is dropped.
const dgram=require('dgram'),os=require('os');
exports.create=function({probeSsrc,feedbackDelay=0,interval=100,pathDelay=0,withholdMs=0,burstPackets=0,fecLoss,fecDrops=12}={}) {
  const local=new Set(Object.values(os.networkInterfaces()).flat().filter(a=>a.family==='IPv4').map(a=>a.address));
  const relays=new Map();let percent=0,closed=false;
  async function candidate(value,uuid,session) {
    if(closed)throw Error('UDP relay is closed');
    const words=value.replace(/^a=/,'').trim().split(/\s+/);
    if(words[2]?.toLowerCase()!=='udp'||!local.has(words[4])||words[7]!=='host')return null;
    const host=words[4],port=Number(words[5]);
    if(!Number.isInteger(port)||port<1||port>65535)throw Error('Invalid publisher ICE port');
    const key=[uuid,session,host,port].join('|');
    if(!relays.has(key)) {
      const socket=dgram.createSocket('udp4');
      const r={uuid,session,host,port,socket,rtp:0,dropped:0,forwarded:0,lastRtpMs:0,ssrc:{},errors:[]};
      const missing=new Map();
      // Use a time schedule for bitrate comparisons. A packet-count interval
      // would inject twice as many losses when the bitrate doubles.
      let nextBurst, remaining=0;
      let frameTime, fragments=0, lastDrop=0, prime=8, marked=false, targets=0;
      function dropProbe(count,data,ts) {
        if(fecLoss) {
          // The marker ends the media fragments, before any parity for this frame.
          if(ts!==frameTime){frameTime=ts;fragments=0;marked=false;}
          const parity=marked, marker=!!(data[1]&128);
          if(marker)marked=true;
          ++fragments;
          if(!percent)return false;
          // Trigger light-loss protection with a short, repairable burst.
          if(prime){--prime;lastDrop=count;return 'retry';}
          if(count-lastDrop<interval)return false;
          // Keep the loss count comparable when the publisher sends plain H.264.
          const fallback=fecLoss==='parity'&&targets>0&&(data[1]&127)===96;
          if((data[1]&127)!==116&&!fallback)return false;
          if(fecLoss==='tail') {
            // Block all retries of a 1-9 fragment tail after a full 16-packet group.
            if(!marker||fragments<=16||fragments%16===0||fragments%16>9)return false;
          } else {
            // Allow normal retransmission for all comparison drops.
            if(marker||(!fallback&&parity!==(fecLoss==='parity'))||targets>=fecDrops)return false;
            const s=r.ssrc[probeSsrc];
            if(fallback)s.fallbackDrops=(s.fallbackDrops||0)+1;
            else if(parity)s.parityDrops=(s.parityDrops||0)+1;
          }
          ++targets;
          lastDrop=count;
          return fecLoss==='tail' ? 'block' : 'retry';
        }
        if(!percent)return false;
        if(!burstPackets)return count%interval<percent ? 'retry' : false;
        const now=performance.now();
        nextBurst??=now+800;
        if(now>=nextBurst) {
          nextBurst+=2000;
          remaining=burstPackets;
        }
        if(!remaining)return false;
        --remaining;
        return 'retry';
      }
      relays.set(key,r);
      socket.on('error',e=>r.errors.push(String(e)));
      socket.on('message',(data,from)=>{
        if(closed||!local.has(from.address))return;
        if(from.address===host&&from.port===port) {
          if(!r.receiver)return;
          const rtp=data.length>=12&&(data[0]&0xc0)===0x80&&!(data[1]>=192&&data[1]<=223);
          if(rtp) {
            r.rtp++;r.lastRtpMs=Date.now();
            const id=data.readUInt32BE(8),s=r.ssrc[id]||=( {received:0,dropped:0} );s.received++;
            if(id===probeSsrc) {
              // Count returns of deliberately withheld sequence numbers on
              // this local path, independently of the receiver's NACK count.
              const seq=data.readUInt16BE(2), ts=data.readUInt32BE(4);
              const key=fecLoss ? ts*65536+seq : seq, lost=missing.get(key);
              if(lost) {
                // Model repeated loss of the same packet without delaying
                // unrelated media or holding the first NACK at the receiver.
                if (lost.block || Date.now()-lost.time<withholdMs) {
                  s.withheldRetries=(s.withheldRetries||0)+1;
                  r.dropped++;
                  return;
                }
                missing.delete(key);
                s.repaired=(s.repaired||0)+1;
                s.maxDistance=Math.max(s.maxDistance||0,s.received-lost.index);
                s.maxAge=Math.max(s.maxAge||0,Date.now()-lost.time);
              } else {
                const drop=dropProbe(s.received,data,ts);
                if(drop) {
                  const block=drop==='block';
                  if(block)(s.fecTimestamps??=[]).push(ts);
                  missing.set(key,{index:s.received,time:Date.now(),block});
                  r.dropped++;s.dropped++;return;
                }
              }
            } else if(!probeSsrc&&percent>0&&r.rtp%100<percent){r.dropped++;s.dropped++;return;}
          }
          r.forwarded++;
          const receiver=r.receiver;
          if (pathDelay) setTimeout(()=>{if(!closed)socket.send(data,receiver.port,receiver.address);},pathDelay);
          else socket.send(data,receiver.port,receiver.address);
        } else {
          // ICE associates this socket with one remote transport. A replacement
          // transport uses another candidate/session mapping.
          r.receiver={address:from.address,port:from.port};
          const delay=pathDelay+(percent ? feedbackDelay : 0);
          if(delay) {
            setTimeout(()=>{if(!closed)socket.send(data,port,host);},delay);
          } else socket.send(data,port,host);
        }
      });
      r.ready=new Promise((resolve,reject)=>{socket.once('error',reject);socket.bind(0,host,()=>{
        if (probeSsrc) {
          socket.setRecvBufferSize(4*1024*1024);
          socket.setSendBufferSize(4*1024*1024);
        }
        r.relayPort=socket.address().port;resolve();
      });});
    }
    await relays.get(key).ready;
    words[5]=String(relays.get(key).relayPort);
    return words.join(' ');
  }
  async function transform(data,outbound) {
    if(closed)return null;
    const message=JSON.parse(data.toString());
    if(typeof message.description==='string'&&!message.vector)message.description=JSON.parse(message.description);
    if(typeof message.candidates==='string'&&!message.vector)message.candidates=JSON.parse(message.candidates);
    if(message.vector&&(message.description||message.candidate||message.candidates))throw Error('UDP review requires unencrypted signaling');
    if(message.description?.sdp) {
      const lines=[];
      for(const line of message.description.sdp.split(/\r?\n/)) {
        if(line.startsWith('a=candidate:')) {
          if(outbound){const c=await candidate(line,message.UUID,message.session);if(c)lines.push('a='+c);}
        } else lines.push(line);
      }
      message.description.sdp=lines.join('\r\n');
    }
    if(message.candidate||message.candidates) {
      if(!outbound)return null; // prevent direct-path checks bypassing the relay
      const rewrite=async c=>{
        if(typeof c==='string')c=JSON.parse(c);
        const value=await candidate(c.candidate,message.UUID,message.session);
        return value?{...c,candidate:value}:null;
      };
      if(message.candidate){message.candidate=await rewrite(message.candidate);if(!message.candidate)return null;}
      if(message.candidates){message.candidates=(await Promise.all(message.candidates.map(rewrite))).filter(Boolean);if(!message.candidates.length)return null;}
    }
    return JSON.stringify(message);
  }
  return {transform,setLoss(value){if(!Number.isInteger(value)||value<0||value>100)throw Error('Loss percent must be an integer from 0 to 100');percent=value;},
    snapshot(){return [...relays.values()].map(({socket,ready,...r})=>structuredClone(r));},
    close(){closed=true;for(const r of relays.values())r.socket.close();}};
};
