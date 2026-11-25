function page=gps_lnav_dummy(sf,number)
%GPS_LNAV_DUMMY Explicit unavailable-almanac page, never a UTC/health substitute.
payload=repmat(uint32(hex2dec('AAAAAA')),1,8);
payload(1)=uint32(hex2dec('40AAAA'));
payload(8)=uint32(hex2dec('AAAAA8'));
page=gnss.gps_lnav_page(sf,number,payload);
end
