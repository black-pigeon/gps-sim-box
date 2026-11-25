function [data,next] = gps_lnav_decode(word,previous)
%GPS_LNAV_DECODE Check parity and remove D30* data inversion.
% A supplied previous-word state is required; no synchronization guessing.
word=lnav_uint(word,30,'word');previous=lnav_uint(previous,2,'previous');
data=bitshift(word,-6);
if bitget(previous,1),data=bitxor(data,uint32(hex2dec('FFFFFF')));end
if lnav_parity(data,previous)~=bitand(word,uint32(63))
    error('gnss:LnavParity','LNAV word failed parity');
end
next=uint8(bitand(word,uint32(3)));
end
