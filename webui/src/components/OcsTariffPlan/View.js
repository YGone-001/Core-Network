import PropTypes from 'prop-types';

import styled from 'styled-components';
import oc from 'open-color';
import { media } from 'helpers/style-utils';

import EditIcon from 'react-icons/lib/md/edit';
import DeleteIcon from 'react-icons/lib/md/delete';
import CloseIcon from 'react-icons/lib/md/close';

import { Modal, Tooltip, Dimmed } from 'components';

const Wrapper = styled.div`
  display: flex;
  flex-direction: column;
  postion: relative;
  width: 1300px;

  ${media.mobile`
    width: calc(100vw - 2rem);
  `}

  background: white;
  box-shadow: 0 10px 20px rgba(0,0,0,0.19), 0 6px 6px rgba(0,0,0,0.23);
`

const Header = styled.div`
  position: relative;
  display: flex;

  background: ${oc.gray[1]};

  .title {
    padding: 1.8rem 2rem;
    color: ${oc.gray[8]};
    font-size: 1.5rem;
  }

  .actions {
    position: absolute;
    top: 0;
    right: 0;
    width: 8rem;
    height: 100%;
    display: flex;
    align-items: center;
    justify-content: center;
  }
`;

const CircleButton = styled.div`
  height: 2rem;
  width: 2rem;
  display: flex;
  align-items: center;
  justify-content: center;
  margin: 1px;

  color: ${oc.gray[6]};

  border-radius: 1rem;
  font-size: 1.5rem;

  &:hover {
    color: ${oc.indigo[6]};
  }

  &.delete {
    &:hover {
      color: ${oc.pink[6]};
    }
  }
`

const Body = styled.div`
  display: block;
  margin: 1rem;

  height: 750px;
  ${media.mobile`
    height: calc(100vh - 12rem);
  `}

  overflow: scroll;
`

const PlanSection = styled.div`
  display: flex;
  flex-direction: column;
  margin: 0.5rem auto;
  color: ${oc.gray[9]};

  .header {
    margin: 16px;
    font-size: 20px;
    font-weight: 600;
  }

  .body {
    display: flex;
    flex-direction: row;
    flex: 1;
    margin: 10px;

    .left {
      width: 180px;
      text-align: right;
      font-size: 16px;
      color: ${oc.gray[6]};
      padding-right: 16px;
    }

    .right {
      display: flex;
      flex-direction: column;
      flex: 1;

      .data {
        flex: 1;
        font-size: 16px;
        margin: 6px;
      }
    }
  }
`

const RulesTable = styled.div`
  margin: 16px;

  table {
    width: 100%;
    border-collapse: collapse;
    font-size: 14px;

    th, td {
      border: 1px solid ${oc.gray[3]};
      padding: 8px 10px;
      text-align: left;
      white-space: nowrap;
    }

    th {
      background: ${oc.gray[2]};
      color: ${oc.gray[7]};
      font-weight: 600;
    }

    td {
      color: ${oc.gray[8]};
    }

    tr:nth-child(even) {
      background: ${oc.gray[0]};
    }
  }
`

const StatusBadge = styled.span`
  display: inline-block;
  padding: 0.15rem 0.5rem;
  border-radius: 0.25rem;
  font-size: 12px;
  color: white;
  background: ${p => p.status === 'active' ? oc.green[5] : oc.gray[5]};
`;

const View = ({ visible, disableOnClickOutside, tariffPlan, onEdit, onDelete, onHide }) => {
  const plan_id = (tariffPlan || {}).plan_id;
  const status = (tariffPlan || {}).status;
  const quota_per_grant = (tariffPlan || {}).quota_per_grant;
  const validity_time = (tariffPlan || {}).validity_time;
  const volume_threshold = (tariffPlan || {}).volume_threshold;
  const rules = ((tariffPlan || {}).rules || []);

  return (
    <div>
      <Modal
        visible={visible}
        onOutside={onHide}
        disableOnClickOutside={disableOnClickOutside}>
        <Wrapper>
          <Header>
            <div className="title">{plan_id}</div>
            <div className="actions">
              <Tooltip content='Edit' width="60px">
                <CircleButton onClick={() => onEdit(plan_id)}><EditIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Delete' width="60px">
                <CircleButton className="delete" onClick={() => onDelete(plan_id)}><DeleteIcon/></CircleButton>
              </Tooltip>
              <Tooltip content='Close' width="60px">
                <CircleButton className="delete" onClick={onHide}><CloseIcon/></CircleButton>
              </Tooltip>
            </div>
          </Header>
          <Body>
            <PlanSection>
              <div className="header">
                Plan Information
              </div>
              <div className="body">
                <div className="left">Plan ID</div>
                <div className="right">
                  <div className="data">{plan_id}</div>
                </div>
              </div>
              <div className="body">
                <div className="left">Status</div>
                <div className="right">
                  <div className="data">
                    <StatusBadge status={status}>{status}</StatusBadge>
                  </div>
                </div>
              </div>
            </PlanSection>
            <PlanSection>
              <div className="header">
                Plan Defaults
              </div>
              <div className="body">
                <div className="left">Quota per Grant</div>
                <div className="right">
                  <div className="data">{quota_per_grant != null ? quota_per_grant : 'N/A'} bytes</div>
                </div>
              </div>
              <div className="body">
                <div className="left">Validity Time</div>
                <div className="right">
                  <div className="data">{validity_time != null ? validity_time : 'N/A'} seconds</div>
                </div>
              </div>
              <div className="body">
                <div className="left">Volume Threshold</div>
                <div className="right">
                  <div className="data">{volume_threshold != null ? volume_threshold : 'N/A'} bytes</div>
                </div>
              </div>
            </PlanSection>
            <PlanSection>
              <div className="header">
                Rules ({rules.length})
              </div>
              <RulesTable>
                <table>
                  <thead>
                    <tr>
                      <th>Rule ID</th>
                      <th>APN</th>
                      <th>Rating Group</th>
                      <th>Service ID</th>
                      <th>Charging Type</th>
                      <th>Unit</th>
                      <th>Quota</th>
                      <th>Validity</th>
                      <th>Vol Threshold</th>
                      <th>Priority</th>
                      <th>Status</th>
                    </tr>
                  </thead>
                  <tbody>
                    {rules.map((rule, index) =>
                      <tr key={index}>
                        <td>{rule.rule_id || ''}</td>
                        <td>{rule.apn || ''}</td>
                        <td>{rule.rating_group != null ? rule.rating_group : ''}</td>
                        <td>{rule.service_identifier != null ? rule.service_identifier : ''}</td>
                        <td>{rule.charging_type || ''}</td>
                        <td>{rule.unit || ''}</td>
                        <td>{rule.quota_per_grant != null ? rule.quota_per_grant : ''}</td>
                        <td>{rule.validity_time != null ? rule.validity_time : ''}</td>
                        <td>{rule.volume_threshold != null ? rule.volume_threshold : ''}</td>
                        <td>{rule.priority != null ? rule.priority : ''}</td>
                        <td>{rule.status || ''}</td>
                      </tr>
                    )}
                    {rules.length === 0 &&
                      <tr>
                        <td colSpan="11" style={{textAlign: 'center', color: oc.gray[5]}}>No rules defined</td>
                      </tr>
                    }
                  </tbody>
                </table>
              </RulesTable>
            </PlanSection>
          </Body>
        </Wrapper>
      </Modal>
      <Dimmed visible={visible}/>
    </div>
  )
}

export default View;
