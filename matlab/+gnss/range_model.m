function result = range_model(e,t,receiver_m,velocity_mps)
%RANGE_MODEL Iterated light time, Earth rotation and satellite clock.
% Initial scope: vacuum, no atmosphere, no receiver clock or antenna delays.
% Carrier Doppler is negative for increasing pseudorange. L1 TGD is included
% through sat_state's clock convention; no second group-delay correction.
if numel(receiver_m)~=3 || numel(velocity_mps)~=3 ...
        || ~isreal(receiver_m) || ~isreal(velocity_mps) ...
        || any(~isfinite(receiver_m(:))) || any(~isfinite(velocity_mps(:)))
    error('gnss:ReceiverState','Expected finite ECEF position and velocity');
end
receiver_m=receiver_m(:);velocity_mps=velocity_mps(:);
t=gnss.gps_time(t.week,t.tow);
result=solve(e,t,receiver_m);
delta=0.01;
before=solve(e,gnss.gps_time(t.week,t.tow-delta),receiver_m-velocity_mps*delta);
after=solve(e,gnss.gps_time(t.week,t.tow+delta),receiver_m+velocity_mps*delta);
result.pseudorange_rate_mps=(after.pseudorange_m-before.pseudorange_m)/(2*delta);
result.doppler_hz=-result.pseudorange_rate_mps*1575.42e6/299792458;
result.code_hz=1.023e6+result.doppler_hz/1540;
end

function r=solve(e,t,receiver)
c=299792458;omega=7.2921151467e-5;tau=0.075;
converged=false;
for iteration=1:12
    tx=gnss.gps_time(t.week,t.tow-tau);
    state=gnss.sat_state(e,tx);
    angle=omega*tau;
    rotation=[cos(angle) sin(angle) 0;-sin(angle) cos(angle) 0;0 0 1];
    position=rotation*state.position_m;
    distance=norm(position-receiver);
    next=distance/c;
    if abs(next-tau)<1e-13,converged=true;break;end
    tau=next;
end
if ~converged,error('gnss:LightTime','Propagation iteration did not converge');end
r=struct('geometric_m',distance,'pseudorange_m',distance-c*state.clock_s, ...
    'satellite_rx_frame_m',position,'transmit_time',tx, ...
    'signal_time',gnss.gps_time(tx.week,tx.tow+state.clock_s),'satellite_clock_s',state.clock_s);
end
